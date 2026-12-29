#pragma once

#include <EGL/egl.h>
#include <algorithm>
#ifdef HAVE_GLES3
#include <GLES3/gl3.h>
#else
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#endif
#include <lib/gdi/egl/ganimationeffects.h>
#include <lib/gdi/egl/gselectionanimation.h>
#include <lib/gdi/egl/gselectiongesture.h>
#include <lib/gdi/egl/gtexture_manager.h>
#include <lib/gdi/egl/gvsyncclock.h>
#include <lib/gdi/egl/inative_window_provider.h>
#include <lib/gdi/egl/shader/gadvanced_shader.h>
#include <lib/gdi/egl/shader/gshader.h>
#include <lib/gdi/egl/shader/gtext_shader.h>
#include <lib/gdi/egl/shader/gtexture_shader.h>
#include <lib/gdi/gfont_atlas.h>
#include <lib/gdi/gmaindc.h>
#ifdef DREAMNEXTGEN
#include <lib/gdi/egl/platform/amlogic/amlogic_fb_output.h>
#endif
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <vector>

// E2EGL_TRACE_GL is set to a value other than 0; read once.
bool e2eglTraceGlEnabled();

class gEGLDCAutoInit;
class fbClass;

struct gAnimationFrame {
	GLuint before = 0;   // old content
	GLuint after = 0;    // new content
	eRect damage;        // empty = full frame
	float progress = 0.0f; // already eased
};

class gEGLDC : public gMainDC {
private:
	friend class gSelectionAnimation;
	friend class WindowEffect;
	friend class CompactWindowEffect;

	INativeWindowProvider* m_window_provider;
	fbClass* m_fb;
	EGLDisplay m_egl_display;
	EGLConfig m_egl_config;
	EGLSurface m_egl_surface;
	EGLContext m_egl_context;

	int m_width;
	int m_height;
	int m_surface_width;
	int m_surface_height;
	int m_osd_left;
	int m_osd_top;
	int m_osd_width;
	int m_osd_height;
	// Deferred OSD mapping, see applyPendingOSDPosition().
	eRect m_osd_pending;
	int m_osd_pending_attempts = 0;
	std::atomic<unsigned long long> m_osd_retry_us{0};
	bool applyPendingOSDPosition();
	void setOSDMapping(const eRect& rect);
	int m_egl_major;
	int m_egl_minor;
	int m_gles_version; // 2 or 3
	GLint m_max_texture_size;
	int m_flip_count;
	bool m_preserved_swap;
	bool m_native_window_ready;
	bool m_video_mode_surface_active;
	bool m_graphics_suspended;
	bool m_egl_client_released;
	bool m_surface_lost;
	unsigned long long m_surface_retry_us;
	std::recursive_mutex m_egl_mutex;
	// The context stays bound to the gRC render thread; other threads hand GL work to it.
	std::atomic<bool> m_render_thread_known{false};
	pthread_t m_render_thread;
#ifdef DREAMNEXTGEN
	// No EGL window surface: the scene is copied into the framebuffer pages.
	AmlogicFramebufferOutput m_fb_output;
#endif

	gShader m_basic_shader;
	gAdvancedShader m_advanced_shader;
	gTextureShader m_texture_shader;
	gTextShader m_text_shader;

	gFontAtlas m_font_atlas;
	gTextureManager m_texture_manager;
	unsigned int m_textRenderErrorCount = 0;
	bool m_fontAtlasRetrySmaller = false;

	struct PendingWindowAnimation {
		bool active;
		bool show;
		eRect rect;
		int style = 0;
		int durationMs = 0;
		bool explicitStyle = false;
		gWindowCorners corners;
		gAnimationToken completion;
		PendingWindowAnimation() : active(false), show(true), rect(eRect()) {}
	};

	PendingWindowAnimation m_pending_window_animation;

	void renderEventFrame();
	bool eventAnimationCanStep() const {
		return m_animation_deadline && !m_selection.repaintPending() &&
			((m_event_animation.scene && sceneFramebufferActive()) || selectionDamageGesture());
	}
	struct EventAnimation {
		bool is_selection = false;
		bool compact = false;
		bool scene = false;
		bool show = true;
		GLuint oldFrame = 0;
		GLuint newFrame = 0;
		eRect source;
		std::shared_ptr<gAnimationEffect> effect;
		unsigned long long started = 0;
		int durationMs = 0;
		int style = 0;
		int frames = 0;
		// Slowest frame of the gesture up to the point the vsync has to follow.
		unsigned int workMaxUs = 0;
		// Collected only with E2EGL_TRACE_GL; dispatch timestamp, not queue wait.
		unsigned long long first_seen_us = 0;
		int queued_opcodes = 0;
		int queued_draws = 0;
		gAnimationToken completion;
		gSelectionAnimation* selection = nullptr;
	} m_event_animation;
	std::atomic<unsigned long long> m_animation_deadline{0};
	// Without a source, or with vsync pacing off, frames keep fixed delays.
	std::unique_ptr<gVsyncSource> m_vsync_source;
	gVsyncClock m_vsync;
	// presentedUs: frame start until the present returned.
	unsigned long long eventFrameDeadline(unsigned long long started, unsigned int drawUs, unsigned int presentedUs);
	void presentEventUpdate();
	void executeFlush(const gOpcode* opcode, unsigned long long drawStartUs, bool liveWindowAnimation);
	void presentLiveWindowUpdate();
	void presentFlush();
	void foldSelectionRepaint();
	gSelectionGesture m_selection;
	bool selectionDamageAllowed() const;
	bool selectionDamageGesture() const;
	bool selectionCoveredBy(const eRect& bounds, const gRegion& clip) const;
	GLuint* frameTextureSlot(GLuint texture);
	bool copyFrameRectToTexture(GLuint& texture, const eRect& rect);
	void eraseSelectionBar();
	void restoreSelectionDamage(const gSelectionGesture::BarRestore& restore);
	gSelectionGesture::BarRestore m_deferred_restore;
	bool m_discard_compact = false;
	bool updateSelectionDamageTarget(gSelectionSpec& next, gAnimationToken completion);
	bool startEventAnimation(GLuint oldFrame, GLuint newFrame, bool scene, const eRect& source, bool show, int durationMs, std::shared_ptr<gAnimationEffect> effect, int style = 0, bool compact = false, gAnimationToken completion = {});
	void captureSelectionBefore(const char* reason, bool flush);
	bool updateSelectionTarget(gSelectionSpec& next, gAnimationToken completion);
	void finishEventAnimation(bool present);
	void abortEventAnimation();
	GLuint m_compactOld = 0;
	GLuint m_compactNew = 0;
	bool captureSceneTexture(GLuint& texture, const eRect& source);
	void deleteCompactTextures();
	void drawCompactTexture(GLuint texture, const eRect& dest, const eRect& source, float alpha, bool blend, const gWindowCorners& corners = {});
	GLuint m_last_frame_texture;
	GLuint m_animation_frame_texture;
	GLuint m_scene_frame_texture;
	GLuint m_scene_framebuffer;
	// Context state. Temporary offscreen operations restore the binding and viewport.
	GLuint m_bound_framebuffer = 0;
	// Size of the snapshot texture drawToTexture() renders into; empty for the screen.
	eSize m_texture_target;
	gUnmanagedSurface* m_texture_target_surface = nullptr;
	// Keeps the surface, and so its framebuffer, alive while it is bound.
	ePtr<gPixmap> m_texture_target_image;
	GLuint m_texture_target_previous_framebuffer = 0;
	GLint m_texture_target_previous_viewport[4] = {};
	void beginTextureTarget(gPixmap* image);
	void endTextureTarget();
	void dropTextureTarget();
	eRect drawBounds() const { return m_texture_target.isEmpty() ? eRect(0, 0, m_width, m_height) : eRect(ePoint(), m_texture_target); }
	bool m_scene_viewport_set = false;
	// Animation frames on DREAMNEXTGEN go straight into the top-down page.
	bool m_top_down = false;
#ifdef GEGLDC_CHECK_STATE
	// Compares the tracked state above with GL, warns once and resyncs.
	void checkTrackedState();
#endif
	GLuint m_scene_spare_frame_texture;
	GLuint m_scene_animation_old_texture;
	// Complete frame, usable for a full-screen restore.
	bool m_last_frame_valid;
	eRect m_last_frame_osd;
	void markFullFrame();
	bool m_last_frame_presented = false;
	bool m_frame_restore_pending;
	bool m_frame_capture_hold = false;
	bool m_frame_texture_surface;
	bool m_frame_texture_scene_scaled;
	int m_frame_texture_width;
	int m_frame_texture_height;
	int m_scene_frame_width;
	int m_scene_frame_height;
	bool m_scene_frame_valid;
	bool m_scene_animation_old_valid;
	bool m_scene_framebuffer_unavailable;
	bool m_spinner_background_valid;
	int m_spinner_background_width;
	int m_spinner_background_height;
	bool m_spinner_background_clear;
	bool m_spinner_clear_pending;
	int m_capture_socket_fd;
	pthread_t m_capture_thread;
	bool m_capture_thread_started;
	std::atomic<bool> m_capture_thread_stop;

	struct FrameStats {
		unsigned int fill_ops = 0;
		unsigned int fill_rects = 0;
		unsigned int solid_batches = 0;
		unsigned int solid_vertices = 0;
		unsigned int clear_ops = 0;
		unsigned int clear_rects = 0;
		unsigned int rect_ops = 0;
		unsigned int rect_rects = 0;
		unsigned int gradient_ops = 0;
		unsigned int rounded_ops = 0;
		unsigned int line_ops = 0;
		unsigned int line_rects = 0;
		unsigned int blit_ops = 0;
		unsigned int blit_rects = 0;
		unsigned int glyphs = 0;
		unsigned int text_ops = 0;
		unsigned int text_batches = 0;
		unsigned int text_draw_rects = 0;
		unsigned int text_flush_fill = 0;
		unsigned int text_flush_rect = 0;
		unsigned int text_flush_line = 0;
		unsigned int text_flush_blit = 0;
		unsigned int text_flush_clear = 0;
		unsigned int text_flush_state = 0;
		unsigned int text_flush_atlas = 0;
		unsigned int text_flush_limit = 0;
		unsigned int text_overlap_checks = 0;
		unsigned int text_overlap_rect_tests = 0;
		unsigned int font_uploads = 0;
		unsigned int frame_captures = 0;
		unsigned int frame_restores = 0;
		unsigned int frame_copy_draws = 0;
		unsigned int texture_uploads = 0;
#ifdef ENABLE_GLES_TESTLAB
		unsigned int ionUploads = 0;
		unsigned long long ionAvoidedBytes = 0;
#endif
		unsigned int texture_dmabuf_uploads = 0;
		unsigned int nativeImportFailures = 0;
		unsigned int nativeWrites = 0;
		unsigned int contentBlits = 0;
		unsigned int nativeSyncFailures = 0;
		unsigned long long cpuUploadBytes = 0;
		unsigned long long importedBytes = 0;
		unsigned long long nativeWaitUs = 0;
		unsigned long long nativeSyncUs = 0;
		unsigned long long nativeBytes = 0;
		unsigned int texture_32_direct_uploads = 0;
		unsigned int texture16Uploads = 0;
		unsigned int texture_32_converted_uploads = 0;
		unsigned int texture_8_clut_uploads = 0;
		unsigned int texture_8_luma_uploads = 0;
		unsigned int texture_content_cache_hits = 0;
		unsigned int texture_content_cache_misses = 0;
		unsigned long long fill_pixels = 0;
		unsigned long long clear_pixels = 0;
		unsigned long long rect_pixels = 0;
		unsigned long long blit_pixels = 0;
		unsigned long long font_upload_pixels = 0;
		unsigned long long frame_copy_pixels = 0;
		unsigned long long texture_upload_pixels = 0;
		unsigned long long texture_upload_bytes = 0;
		unsigned long long frame_start_us = 0;
		unsigned long long draw_us = 0;
		unsigned long long swap_us = 0;
		unsigned long long capture_us = 0;
		unsigned long long restore_us = 0;
		unsigned long long fill_us = 0;
		unsigned long long rect_us = 0;
		unsigned long long clear_us = 0;
		unsigned long long line_us = 0;
		unsigned long long blit_us = 0;
		unsigned long long text_build_us = 0;
		unsigned long long text_us = 0;
		unsigned long long state_us = 0;
		unsigned long long overlap_us = 0;
		unsigned long long texture_gc_us = 0;
		unsigned long long copy_us = 0;
	};
	FrameStats m_frame_stats;
	unsigned int m_frame_stats_index;

	std::vector<float> m_text_batch_buffer;
	std::vector<eRect> m_text_batch_rects;
	eRect m_text_batch_bounds;
	bool m_text_batch_bounds_valid;
	gRegion m_draw_clip;
	std::vector<float> m_fill_batch_buffer;
	// Scratch vertices of drawRoundedSolidRect(), kept to avoid an allocation per shape.
	std::vector<float> m_rounded_band_vertices;
	std::vector<float> m_rounded_corner_vertices;
	eRect m_fill_batch_bounds;
	gRGB m_fill_batch_color;
	bool m_fill_batch_blend;
	bool m_fill_batch_valid;
	const size_t MAX_BATCH_GLYPHS = 4096;

	enum TextFlushReason {
		textFlushFill,
		textFlushRectangle,
		textFlushLine,
		textFlushBlit,
		textFlushClear,
		textFlushState,
		textFlushAtlas,
		textFlushLimit
	};

	bool tryInitEGL(int version);
	bool makeCurrent(bool* alreadyCurrent = nullptr);
	bool releaseCurrent();
	void unbindContext();
	bool onRenderThread() const;
	bool runOnRenderThread(const std::function<void()>& function);
	void applySwapBehavior();
	void primeEGLSurface(bool preserve_scene = false);
#ifdef DREAMNEXTGEN
	bool createFramebufferOutput();
#endif
	void cleanupEGL();
	// Frees the surface and GL objects; releaseClient also terminates the EGL display and context.
	bool releaseGraphics(bool releaseClient);

	// dedicated opcode handlers
	void executeFillRegion(const gOpcode* op);
	void executeRectangle(const gOpcode* op, const eRect& area, const gRegion& clip);
	void drawRoundedSolidRect(const gRegion& clip, const eRect& area, int radius, int edges, const gRGB& color, bool replaceCoverage);
	void executeLine(const gOpcode* op);
	void executeBlit(const gOpcode* op);
	void executeDrawGlyph(const gOpcode* op);
	void executeClear(const gOpcode* op);
	void drawRegion(const gRegion& region, const gRGB& color, bool blend = false, bool count_stats = true);
	void flushFillBatch();
	void flushFillBatchIfOverlaps(const eRect& area);
	void flushFillBatchIfOverlaps(const gRegion& region);
	bool fillBatchIntersects(const eRect& area) const;
	bool fillBatchIntersects(const gRegion& region) const;
	void drawPixmap(gPixmap* pixmap, const eRect& pos, int flags);
	bool readFramebufferRegion(const eRect& pos, gPixmap* pixmap);
	bool readOSDToBGRA(std::vector<unsigned char>& pixels, int& width, int& height);
	bool writeCaptureFrame(int client_fd);
	void startCaptureServer();
	void stopCaptureServer();
	static void* captureServerThreadEntry(void* arg);
	void captureServerThread();
	bool ensureFrameTexture(GLuint& texture);
	bool copyCurrentFrameToTexture(GLuint& texture);
	void deleteFrameTextures();
	bool sceneFramebufferWanted() const;
	bool sceneFramebufferActive() const;
	bool sceneFramebufferUsesSurfaceScale() const;
	int sceneFramebufferWidth() const;
	int sceneFramebufferHeight() const;
	eRect logicalToSceneRect(const eRect& rect) const;
	bool currentFramebufferIsScene() const;
	bool ensureSceneFramebufferObject(GLuint& texture, GLuint& framebuffer, bool& valid, int width, int height, const char* label);
	bool ensureSceneFramebuffer();
	void deleteSceneFramebuffer();
	void markSurfaceLost();
	bool bindSceneFramebuffer();
	void bindFramebuffer(GLuint framebuffer);
	void bindWindowFramebuffer();
	void bindAnimationFramebuffer();
	bool presentAnimationFrame();
	eRect osdDestinationLogical() const;
	eRect osdDestinationSurface() const;
	eRect logicalToSurfaceRect(const eRect& rect) const;
	void applyWindowViewport();
	void clearSceneFramebuffer();
	bool presentSceneFramebuffer();
	void drawSceneCopy(const eRect& full_frame);
	bool beginSceneFramebufferAnimation();
	void finishSceneFramebufferAnimation();
	bool swapWindowFramebuffer();
	void captureCurrentFrameAsLast();
	void capturePresentedFrame();
	void restoreFrameIfNeeded();
	void queueWindowAnimation(const gAnimationSpec& spec);
	bool runPendingWindowAnimation();
	bool queueSelectionTransition(gAnimationSpec& spec);
	void queueAnimation(const gOpcode* op);
	bool runPendingSelectionTransition();
	void drawBar(const eRect& area, const gBarStyle& bar);
	void drawWindowCover(const gWindowCover& window, const eRect& area, const gBarStyle& bar);
	void copiedTextureSize(GLuint texture, int& width, int& height) const;
	void copyFrameArea(GLuint texture, const eRect& area);
	void drawCopiedFrameTexture(GLuint texture, const eRect& dest, const eRect& source, float alpha, bool blend, const gRoundedClip* clip = nullptr, const gGradientFill* fill = nullptr, const gWindowCorners& corners = {});
	void drawWindowTexture(GLuint texture, const eRect& dest, const eRect& source, float alpha, const gWindowCorners& corners, float u0, float v0, float u1, float v1);
	eRect animatedWindowDestRect(const eRect& source, float visible_progress, bool show, int animation, float* alpha = 0) const;
	eRect stripedWindowDamageRect(const eRect& source) const;
	void drawAnimatedWindowTexture(GLuint texture, const eRect& source, float visible_progress, bool show, int animation, const gWindowCorners& corners);
	void drawStripedWindowTexture(GLuint texture, const eRect& source, float visible_progress, const gWindowCorners& corners);
	eRect clampToScreen(const eRect& rect) const;
	eRect currentSpinnerRect() const;
	gPixmap* currentSpinnerBackground() const;
	void clearSpinnerRect(const eRect& rect);
	bool clearSpinnerBackgroundPixmap(gPixmap* background);
	bool captureSpinnerBackground();
	void updateNativeSpinnerGeometry();
	void drawNativeSpinnerFrame(const eRect& rect);
	void invalidateSpinnerBackground(bool clear_pending = false);
	void resetRectangleState();
	void resetBlitState();
	void flushTextBatch();
	GLuint prepareFontAtlasTexture();
	void recoverFontAtlas();
	void logTextRenderFailure(const char* stage);
	void flushTextBatchForReason(TextFlushReason reason);
	void flushTextBatchIfOverlaps(const eRect& area, TextFlushReason reason);
	void flushTextBatchIfOverlaps(const gRegion& region, TextFlushReason reason);
	void addTextBatchRect(const eRect& rect);
	void noteTextFlushReason(TextFlushReason reason);
	bool textBatchIntersects(const eRect& area);
	bool textBatchIntersects(const gRegion& region);
	eRect lineDrawBounds(const gOpcode::para::pline* op) const;
	void setGlScissor(const eRect& rect);
	bool currentFramebufferUsesSurface() const;
	int surfaceWidth() const;
	int surfaceHeight() const;
	bool updateVideoModeSurfaceSize(const char* reason);
	int scaleSurfaceFloorX(int value) const;
	int scaleSurfaceCeilX(int value) const;
	int scaleSurfaceFloorY(int value) const;
	int scaleSurfaceCeilY(int value) const;
	void resetFrameStats(unsigned long long now_us = 0);
	void addTextureUploadStats();
	void logAndResetFrameStats();

	bool isHardwareAccelerated() const override { return true; }
	// Not from m_pixmap: the render thread swaps it while drawing a snapshot.
	eSize size() override { return eSize(m_width, m_height); }
	bool supportsShowHideAnimations() const override { return true; }
	bool supportsContentAnimations() const override { return true; }
	bool supportsListboxAnimations() const override;
	void fillTextBackground(const gRegion& clip) override;
	void renderGlyph(const ePoint& pos, gPixmap* glyph_mask, const gRGB& color, const gRegion* textClip = nullptr,
		uint64_t atlasKey = 0) override;
	void enableSpinner() override;
	void disableSpinner() override;
	void incrementSpinner() override;

public:
	bool runSurfaceOperation(const std::function<bool(gTextureManager&)>& operation);
	bool initEGL();
#ifdef HAVE_VUPLUS_MIPSEL_EGL
	void setNativeWindowVisible(bool visible) override;
#endif
	gEGLDC(INativeWindowProvider* window_provider = nullptr, int width = 1280, int height = 720);
	virtual ~gEGLDC();

	virtual void setResolution(int xres, int yres, int bpp = 32) override;
	virtual void refresh() override;
	virtual void exec(const gOpcode* opcode);
	void drawOpcode(const gOpcode* opcode);
	ePtr<gDC> createSnapshotDC(const eSize& size, ePtr<gPixmap>& image) override;
	enum class TextureDraw {
		drawn,
		lost,
		unavailable
	};
	// Draws one opcode of dc into its pixmap's GPU texture.
	TextureDraw drawToTexture(gDC& dc, const gOpcode* opcode);
	int islocked() const override;
	// gRC also wakes the render thread for a pending OSD mapping.
	unsigned long long animationFrameDeadlineUs() const override {
		const unsigned long long animation = m_animation_deadline.load();
		const unsigned long long osd = m_osd_retry_us.load();
		return animation && osd ? std::min(animation, osd) : animation ? animation : osd;
	}
	void renderAnimationFrame() override;
	bool canStepAnimationBetweenOpcodes() const override;
	std::string getGraphicsBackend() const override { return "e2egl"; }
	std::string getGraphicsWindowProvider() const override;
	std::string getGraphicsAccelerator() const override;
	std::string getGraphicsBuffering() const override;
	int getGraphicsBufferPages() const override;
	int getGraphicsLogicalWidth() const override { return m_width; }
	int getGraphicsLogicalHeight() const override { return m_height; }
	int getGraphicsSurfaceWidth() const override { return surfaceWidth(); }
	int getGraphicsSurfaceHeight() const override { return surfaceHeight(); }
	int getGraphicsEGLMajor() const override { return m_egl_major; }
	int getGraphicsEGLMinor() const override { return m_egl_minor; }
	int getGraphicsGLESVersion() const override { return m_gles_version; }
	bool getGraphicsPreservedSwap() const override;
	bool getGraphicsVsyncSupported() const override { return m_vsync_source != nullptr; }
#ifdef GEGLDC_CHECK_STATE
	static unsigned int s_tracked_state_mismatches;
#endif
	bool suspendGraphics() override;
	bool resumeGraphics() override;
	bool isGraphicsSuspended() const override { return m_graphics_suspended; }
	std::string getOSDAxis() const override;
	bool hasOSDPosition() const override { return true; }
	bool setOSDPosition(int left, int top, int width, int height) override;

	void flip();
	bool isInitialized() const { return m_egl_context != EGL_NO_CONTEXT; }
	int getGLESVersion() const { return m_gles_version; }
};

void gEGLDCSetAnimationCurrent(int animation);
void gEGLDCSetAnimationSpeed(int speed);
void gEGLDCSetToastAnimationSpeed(int speed);
void gEGLDCSetAnimationListbox(int animation);
// Take effect with the next animation; pacing needs event based animations.
void gEGLDCSetAnimationEvent(int enabled, int vsync);
void gEGLDCSetAnimationProfiles(int enabled, int dialog, int popup, int toast);
