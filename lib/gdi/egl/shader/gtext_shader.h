#pragma once
#ifdef HAVE_GLES3
#include <GLES3/gl3.h>
#else
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#endif
#include <lib/gdi/egl/shader/guniform_cache.h>
#include <lib/gdi/gfont_atlas.h>
#include <stddef.h>

class gTextShader {
private:
	GLuint m_program_id;
	gUniformCache m_uniforms;

	GLint m_projection_location;
	GLint m_texture_location;

	GLuint compileShader(GLenum type, const char* source);

public:
	gTextShader();
	~gTextShader();

	bool init();
	void release(bool contextCurrent = true);
	void bind();

	void setResolution(float width, float height);
	void setFramebufferResolution(float width, float height);
	void drawGlyph(float x, float y, const glyph_uv& uv, float r, float g, float b, float a);
	void drawBatch(const float* vertices, size_t float_count);
	bool drawBatchChecked(const float* vertices, size_t float_count);
};
