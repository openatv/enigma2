#ifndef __grc_h
#define __grc_h

/*
	gPainter ist die high-level version. die highlevel daten werden zu low level opcodes ueber
	die gRC-queue geschickt und landen beim gDC der hardwarespezifisch ist, meist aber auf einen
	gPixmap aufsetzt (und damit unbeschleunigt ist).
*/

// for debugging use:
// #define SYNC_PAINT
#undef SYNC_PAINT

#include <pthread.h>
#include <atomic>
#include <functional>
#include <memory>
#include <stack>
#include <list>
#include <memory>
#include <vector>

#include <string>
#include <lib/base/elock.h>
#include <lib/base/message.h>
#include <lib/gdi/erect.h>
#include <lib/gdi/ganimation.h>
#include <lib/gdi/gpixmap.h>
#include <lib/gdi/region.h>
#include <lib/gdi/gfont.h>
#include <lib/gdi/compositing.h>
#include <lib/gdi/spinner.h>

class eTextPara;

class gDC;

// Render thread writes completion; a native GUI timer delivers the signal on
// the main thread. No widget pointer is retained by a render command.
struct gAnimationCompletion {
	std::atomic<bool> done{false};
};
typedef std::shared_ptr<gAnimationCompletion> gAnimationToken;

inline void completeAnimation(gAnimationToken& token) {
	if (token) token->done = true;
	token.reset();
}

class gAnimationCompletionGuard {
	gAnimationToken token;
public:
	explicit gAnimationCompletionGuard(gAnimationToken value) : token(value) {}
	~gAnimationCompletionGuard() { if (token) token->done = true; }
	void transfer() { token.reset(); }
};

enum class gAnimationKind {
	Window,
	Selection,
};

struct gAnimationWindowSpec {
	eRect rect;
	bool show = true;
	int style = -1;      // < 0: adaptive style
	int durationMs = 0;
	// The window's rounded corners; what is behind them stays in place.
	int radius = 0;
	uint8_t radiusEdges = 0;
};

struct gAnimationSelectionSpec : gSelectionMove {
	// Ends the sender's gesture.
	bool cancel = false;
	gRGB backgroundColor;
	std::vector<gRGB> gradientColors;
	uint8_t gradientOrientation = 0;
	bool gradientAlphaBlend = false;
	// Selected rows have baseColor below their gradient and rounded shape.
	bool filled = false;
	gRGB baseColor;
	int radius = 0;
	uint8_t radiusEdges = 0;
	ePtr<gPixmap> selectionPixmap;
};

struct gAnimationSpec {
	gAnimationKind kind = gAnimationKind::Window;
	// Completes when the animation finishes, or immediately when it is unsupported or superseded.
	gAnimationToken completion;
	// Only the payload matching kind is meaningful; the other one stays empty.
	gAnimationWindowSpec window;
	gAnimationSelectionSpec selection;
};

// Queued draws keep their images and budget reservation alive after widget close.
struct gContentTransition {
	ePtr<gPixmap> before, after;
	unsigned long long bytes = 0;
	bool beforePremultiplied = true, afterPremultiplied = true;
	int blitFlags = gPixmap::blitAlphaBlend;
	int radius = 0;
	uint8_t edges = 0;
	// Set by the render thread when the content is gone, e.g. with its GL context; the widget then ends the fade.
	std::atomic<bool> failed{false};
	static std::atomic<unsigned long long> liveBytes;
	static std::atomic<unsigned long long> limitBytes;
	static std::shared_ptr<gContentTransition> reserve(unsigned long long bytes);
	~gContentTransition();
};
struct gOpcode
{
	enum Opcode
	{
		renderText,
		renderPara,
		setFont,

		fill,
		fillRegion,
		clear,
		blit,
		gradient,
		rectangle,

		setPalette,
		mergePalette,

		line,

		setBackgroundColor,
		setForegroundColor,

		setBackgroundColorRGB,
		setForegroundColorRGB,

		setGradient,
		setRadius,
		setBorder,

		setOffset,

		setClip,
		addClip,
		popClip,

		flush,

		waitVSync,
		flip,
		notify,

		enableSpinner,
		disableSpinner,
		incrementSpinner,

		shutdown,

		setCompositing,
		startAnimation,
		invoke,
		blitTransition,
	} opcode;
	gDC *dc;
	union para
	{
		struct pfillRect
		{
			eRect area;
		} *fill;

		struct pfillRegion
		{
			gRegion region;
		} *fillRegion;

		struct prenderText
		{
			eRect area;
			char *text;
			int flags;
			int border;
			gRGB bordercolor;
			int markedpos;
			int scrollpos;
			std::shared_ptr<int> offset; // The widget can be deleted before the text is drawn.
			int tabwidth;
		} *renderText;

		struct prenderPara
		{
			ePoint offset;
			eTextPara *textpara;
		} *renderPara;

		struct psetFont
		{
			gFont *font;
		} *setFont;

		struct psetPalette
		{
			gPalette *palette;
		} *setPalette;

		struct pblit
		{
			gPixmap *pixmap;
			int flags;
			eRect position;
			eRect clip;
		} *blit;

		struct pgradient
		{
			std::vector<gRGB> colors;
			uint8_t orientation;
			bool alphablend;
			int fullSize;
		} *gradient;

		struct pradius
		{
			int radius;
			uint8_t edges;
		} *radius;

		struct pborder
		{
			gRGB color;
			int width;
		} *border;

		struct prectangle
		{
			eRect area;
			bool useNew;
		} *rectangle;

		struct pmergePalette
		{
			gPixmap *target;
		} *mergePalette;

		struct pline
		{
			ePoint start, end;
		} *line;

		struct psetClip
		{
			gRegion region;
		} *clip;

		struct psetColor
		{
			gColor color;
		} *setColor;

		struct psetColorRGB
		{
			gRGB color;
		} *setColorRGB;

		struct psetOffset
		{
			ePoint value;
			int rel;
		} *setOffset;

		gCompositingData *setCompositing;

		gAnimationSpec *animationSpec;

		std::function<void()> *invoke;
		struct pblitTransition {
			std::shared_ptr<gContentTransition> content;
			eRect position;
			float progress;
		} *blitTransition;
	} parm;
};

#define MAXSIZE 2048

/* gRC is the singleton which controls the fifo and dispatches commands */
class gRC : public iObject, public sigc::trackable
{
	DECLARE_REF(gRC);
	friend class gPainter;
	static gRC *instance;

#ifndef SYNC_PAINT
	static void *thread_wrapper(void *ptr);
	pthread_t the_thread;
	pthread_mutex_t mutex;
	pthread_cond_t cond;
#endif
	void *thread();

	gOpcode queue[MAXSIZE];
	int rp, wp;

	eFixedMessagePump<int> m_notify_pump;
	void recv_notify(const int &i);

	ePtr<gDC> m_spinner_dc;
	ePtr<gDC> m_animation_dc;
	int m_spinner_enabled;

	int m_spinneronoff;
	int m_spinner_suspended;
	unsigned long long m_spinner_suspend_until;

	bool spinnerSuspended() const;
	void enableSpinner();
	void disableSpinner();

	ePtr<gCompositingData> m_compositing;

	int m_prev_idle_count;

public:
	gRC();
	virtual ~gRC();

	void submit(const gOpcode &o);
	void invoke(const std::function<void()>& function, gDC* dc = nullptr);

#ifdef CONFIG_ION
	void lock();
	void unlock();
#endif

	sigc::signal<void()> notify;

	void setSpinnerDC(gDC *dc) { m_spinner_dc = dc; }
	void setSpinnerOnOff(int onoff) { m_spinneronoff = onoff; }
	void setSpinnerColor(unsigned int color);
	void suspendSpinner();
	void resumeSpinner(int hold_ms = 0);

	static gRC *getInstance();
};

/* gPainter is the user frontend, which in turn sends commands through gRC */
class gPainter
{
	ePtr<gDC> m_dc;
	ePtr<gRC> m_rc;
	friend class gRC;

	gOpcode *beginptr;
	void begin(const eRect &rect);
	void end();

public:
	gPainter(gDC *dc, eRect rect = eRect());
	virtual ~gPainter();

	void setBackgroundColor(const gColor &color);
	void setForegroundColor(const gColor &color);

	void setBackgroundColor(const gRGB &color);
	void setForegroundColor(const gRGB &color);

	void setBorder(const gRGB &borderColor, int width);
	void setGradient(const std::vector<gRGB> &colors, uint8_t orientation, bool alphablend, int fullSize = 0);
	void setRadius(int radius, uint8_t edges);

	void setFont(gFont *font);
	/* flags only THESE: */
	enum
	{
		// todo, make mask. you cannot align both right AND center AND block ;)
		RT_HALIGN_BIDI = 0, /* default */
		RT_HALIGN_LEFT = 1,
		RT_HALIGN_RIGHT = 2,
		RT_HALIGN_CENTER = 4,
		RT_HALIGN_BLOCK = 8,

		RT_VALIGN_TOP = 0, /* default */
		RT_VALIGN_CENTER = 16,
		RT_VALIGN_BOTTOM = 32,

		RT_WRAP = 64,
		RT_ELLIPSIS = 128,
		RT_BLEND = 256,
		RT_UNDERLINE = 512,
		RT_SCROLL = 1024
	};
	void renderText(const eRect &position, const std::string &string, int flags = 0, gRGB bordercolor = gRGB(), int border = 0, int markedpos = -1, const std::shared_ptr<int> &offset = nullptr, int tabwidth = -1);

	void renderPara(eTextPara *para, ePoint offset = ePoint(0, 0));

	void fill(const eRect &area);
	void fill(const gRegion &area);

	void clear();

	enum
	{
		BT_ALPHATEST = 1,
		BT_ALPHABLEND = 2,
		BT_SCALE = 4, /* will be automatically set by blitScale */
		BT_KEEP_ASPECT_RATIO = 8,
		BT_FIXRATIO = 8,
		BT_HALIGN_CENTER = 16,
		BT_HALIGN_RIGHT = 32,
		BT_VALIGN_CENTER = 64,
		BT_VALIGN_BOTTOM = 128
	};

	enum
	{
		GRADIENT_OFF = 0,
		GRADIENT_VERTICAL = 1,
		GRADIENT_HORIZONTAL = 2
	};

	void blitScale(gPixmap *pixmap, const eRect &pos, const eRect &clip=eRect(), int flags=0, int aflags = BT_SCALE);
	void blit(gPixmap *pixmap, ePoint pos, const eRect &clip=eRect(), int flags=0);
	void blit(gPixmap *pixmap, const eRect &pos, const eRect &clip=eRect(), int flags=0);
	void blitTransition(std::shared_ptr<gContentTransition> content, const eRect& position, float progress);

	void drawRectangle(const eRect &area, bool useNew=false);

	void setPalette(gRGB *colors, int start = 0, int len = 256);
	void setPalette(gPixmap *source);
	void mergePalette(gPixmap *target);

	void line(ePoint start, ePoint end);

	void setOffset(ePoint abs);
	void moveOffset(ePoint rel);
	void resetOffset();

	void resetClip(const gRegion &clip);
	void clip(const gRegion &clip);
	void clippop();

	void waitVSync();
	void flip();
	void notify();
	void setCompositing(gCompositingData *comp);

	void flush();
	void startAnimation(gAnimationSpec spec);
	void sendShow(ePoint point, eSize size, int animation = -1, int durationMs = 0);
	void sendHide(ePoint point, eSize size, int animation = -1, int durationMs = 0);
	void sendWindowAnimation(const gAnimationWindowSpec& window, gAnimationToken completion);
	void sendListboxAnimation(gAnimationSelectionSpec selection);
	void sendListboxAnimationCancel(unsigned long long source = 0);

	/* Returns the underlying DC so widgets can query e.g. isHardwareAccelerated()
	 * at paint time without reaching into private members. */
	const gDC *getDC() const { return m_dc; }
};

#ifndef SWIG
// Longest prefix of text that fits into area with an ellipsis, or text if it
// fits. laidOut receives the result as one line without border or marking.
std::string shortenWithEllipsis(const std::string &text, const gFont *font, int tabwidth, const eRect &area, ePtr<eTextPara> *laidOut = nullptr);
#endif

class gDC : public iObject
{
	DECLARE_REF(gDC);
	friend class eTextPara;

	// Glyph rendering consumes this clip synchronously during a text blit.
	gRegion m_text_clip;

protected:
	ePtr<gPixmap> m_pixmap;

	gColor m_foreground_color, m_background_color;
	gRGB m_foreground_color_rgb, m_background_color_rgb;
	ePtr<gFont> m_current_font;
	ePoint m_current_offset;

	std::vector<gRGB> m_gradient_colors;
	uint8_t m_gradient_orientation;
	bool m_gradient_alphablend;
	int m_gradient_fullSize;

	int m_radius;
	uint8_t m_radius_edges;

	gRGB m_border_color;
	int m_border_width;

	std::stack<gRegion> m_clip_stack;
	gRegion m_current_clip;

	ePtr<gPixmap> m_spinner_saved_HD, m_spinner_temp_HD, m_spinner_saved_FHD, m_spinner_temp_FHD;
	ePtr<gPixmap> *m_spinner_pic;
	eRect m_spinner_pos_HD;
	eRect m_spinner_pos_FHD;
	int m_spinner_num, m_spinner_i;
	bool m_nativeSpinner = false, m_nativeSpinnerVisible = false;
	std::atomic<unsigned int> m_spinnerColor{0x2b7fd9};
	gSpinner m_spinnerRenderer;
	ePtr<gPixmap> m_nativeSpinnerFrame, m_nativeSpinnerSaved, m_nativeSpinnerTemp;
	ePoint m_nativeSpinnerPosition;
	eRect m_nativeSpinnerRect;
	eSize m_nativeSpinnerScreen;
	uint64_t m_nativeSpinnerStart = 0;
	void drawNativeSpinner();
	void discardOpcode(const gOpcode *opcode);
	// Exchanges what drawing opcodes read and set: target, colours, font, offset and clips.
	void swapDrawState(gDC& other);

	virtual void fillTextBackground(const gRegion &clip);

public:
	virtual void exec(const gOpcode *opcode);
	gDC(gPixmap *pixmap);
	gDC();
	virtual ~gDC();
	gRegion &getClip() { return m_current_clip; }
	int getPixmap(ePtr<gPixmap> &pm)
	{
		pm = m_pixmap;
		return 0;
	}
	gRGB getRGB(gColor col);
	virtual eSize size() { return m_pixmap->size(); }
	virtual int islocked() const { return 0; }
	virtual bool isHardwareAccelerated() const { return false; }
	virtual bool supportsShowHideAnimations() const { return false; }
	virtual bool supportsListboxAnimations() const { return false; }
	virtual bool supportsContentAnimations() const { return false; }
	// A DC drawing a widget snapshot of the given size; image receives the pixmap it fills.
	virtual ePtr<gDC> createSnapshotDC(const eSize& size, ePtr<gPixmap>& image);
	virtual bool supportsAnimation(gAnimationKind kind) const {
		return kind == gAnimationKind::Selection ? supportsListboxAnimations() : supportsShowHideAnimations();
	}
	// Render-thread deadlines allow animation frames without blocking queued UI work.
	virtual unsigned long long animationFrameDeadlineUs() const { return 0; }
	virtual void renderAnimationFrame() {}
	// Only when animated and painted frames target different buffers.
	// Render thread only.
	virtual bool canStepAnimationBetweenOpcodes() const { return false; }

	// atlasKey identifies the glyph's bitmap (see glyphAtlasKey in font.cpp); 0 if unknown.
	virtual void renderGlyph(const ePoint &pos, gPixmap *glyph_mask, const gRGB &color, const gRegion *textClip = nullptr,
		uint64_t atlasKey = 0);

	virtual void enableSpinner();
	virtual void disableSpinner();
	virtual void incrementSpinner();
	virtual void setSpinner(eRect pos, ePtr<gPixmap> *pic, int len);
	void setNativeSpinner(ePoint position, unsigned int color);
	void setSpinnerColor(unsigned int color) { m_spinnerColor.store(color, std::memory_order_relaxed); }
	int spinnerInterval() const { return m_nativeSpinner ? 33 : 100; }
	void invalidateNativeSpinner() { m_nativeSpinnerVisible = false; m_nativeSpinnerScreen = eSize(); }

};

#endif
