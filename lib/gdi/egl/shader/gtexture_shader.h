#pragma once

#ifdef HAVE_GLES3
#include <GLES3/gl3.h>
#else
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#endif
#include <lib/gdi/egl/shader/guniform_cache.h>
#include <lib/gdi/erect.h>
#include <lib/gdi/gpixmap.h>
#include <vector>

// Two rectangles with the same rounded corners; only what lies in both is drawn.
struct gRoundedClip {
	eRect first;
	eRect second;
	int radius;
	uint8_t edges;
};

// The gradient painted into gRoundedClip::second.
struct gGradientFill {
	const std::vector<gRGB>& colors; // two or three
	bool vertical;
	bool blended; // over base
	gRGB base;
	// A translucent window in front, blended over the gradient.
	GLuint window;
	eRect window_rect;
};

class gTextureShader {
public:
	/*
	 * Alpha test modes, matching gPixmap::blit with blitAlphaTest:
	 * unscaled 32-bit sources skip only texels with alpha 0, scaled sources
	 * and 8-bit palette sources skip texels with alpha below 128.
	 */
	enum {
		alphaTestOff = 0,
		alphaTestThreshold128 = 1,
		alphaTestNonZero = 2
	};

	static int alphaTestMode(bool alphaTest, bool scaled, bool palette)
	{
		if (!alphaTest)
			return alphaTestOff;
		return (scaled || palette) ? alphaTestThreshold128 : alphaTestNonZero;
	}

private:
	GLuint m_program_id;
	GLuint m_vbo;
	gUniformCache m_uniforms;

	GLint m_projection_location;
	GLint m_texture_location;
	GLint m_alpha_location;
	GLint m_alpha_test_location;
	GLint m_luma_texture_location;
	GLint m_output_bgra_location;
	GLint previousTextureLocation, transitionLocation;
	GLint currentPremultipliedLocation, previousPremultipliedLocation;

	GLint m_rect_size_location;
	GLint m_rect_scale_location;
	GLint m_radius_location;
	GLint m_edges_location;

	// ES2-only per-corner radius uniforms (replaces integer bitmask u_edges)
	GLint m_edges_tl_location;
	GLint m_edges_tr_location;
	GLint m_edges_bl_location;
	GLint m_edges_br_location;

	GLuint m_copy_program_id;
	GLint m_copy_offset_location;
	GLint m_copy_direction_location;
	void initCopyProgram();

	struct ClipProgram {
		GLuint id = 0;
		GLint projection = -1;
		GLint first = -1;
		GLint second = -1;
		GLint radii = -1;
		GLint colors = -1;
		GLint base = -1;
		GLint options = -1;
		GLint window_rect = -1;
	};
	ClipProgram m_clip_program;
	ClipProgram m_content_program;
	float m_projection[16];
	void initClipProgram(ClipProgram& clip, bool content);
	void setProjection(float width, float height, bool y_up);
	void drawQuad(float x, float y, float width, float height, float u0, float v0, float u1, float v1);

	GLuint compileShader(GLenum type, const char* source);
	void bindVAO();
	void unbindVAO();

public:
	gTextureShader();
	~gTextureShader();

	bool init();
	void release(bool contextCurrent = true);
	void bind();

	bool isInitialized() const { return m_program_id != 0; }
	void setResolution(float width, float height);
	void setFramebufferResolution(float width, float height);
	// Copies a texture exactly the viewport's size, opaque, with no scaling.
	// top_down_height: the texture's height where the target is drawn top-down.
	// Returns false where the copy program is unavailable (GLES2).
	bool drawFrameCopy(GLuint texture_id, int origin_x, int origin_y, int top_down_height = 0);
	// Copies texels unblended where both shapes of the clip are fully covered.
	bool drawClippedCopy(const eRect& dest, GLuint texture_id, float u0, float v0, float u1, float v1, const gRoundedClip& clip, const gGradientFill* fill = nullptr);
	// The mask starts at mask_x, mask_y on the screen. Its size and the radius are in its own
	// pixels, mask_scale_x, mask_scale_y of them per screen pixel.
	void drawTexture(float x, float y, float width, float height, GLuint texture_id, float global_alpha = 1.0f, float radius = 0.0f, uint8_t edges = 0, float u0 = 0.0f, float v0 = 0.0f,
					 float u1 = 1.0f, float v1 = 1.0f, int alpha_test = alphaTestOff, bool luma_texture = false, float mask_x = 0.0f, float mask_y = 0.0f, float mask_width = -1.0f,
					 float mask_height = -1.0f, bool output_bgra = false, GLuint previousTexture = 0, float transition = 1.0f, bool currentPremultiplied = false, bool previousPremultiplied = false,
					 float mask_scale_x = 1.0f, float mask_scale_y = 1.0f);
};
