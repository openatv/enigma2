#pragma once

#ifdef HAVE_GLES3
#include <GLES3/gl3.h>
#else
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#endif
#include <lib/gdi/egl/shader/guniform_cache.h>
#include <lib/gdi/gpixmap.h>
#include <vector>

class gAdvancedShader {
private:
	GLuint m_program_id;
	gUniformCache m_uniforms;
	GLuint m_vbo;
	int m_vbo_vertices; // size of m_vbo in vertices

	GLint m_projection_location;
	GLint m_rect_size_location;
	GLint m_radius_location;
	GLint m_edges_location;
	GLint m_solid_color_location;
	GLint m_alphablend_location;
	GLint m_border_width_location;
	GLint m_border_color_location;
	GLint m_coveragePassLocation;

	// Gradient uniforms
	GLint m_gradient_colors_location;
	GLint m_gradient_stops_location; // array of floats
	GLint m_num_stops_location;
	GLint m_gradient_orientation_location;
	GLint m_gradient_extent_location;

	// ES2-only per-corner radius uniforms (replaces integer bitmask u_edges)
	// GLSL ES 1.00 does not support bitwise operations on integer uniforms.
	GLint m_edges_tl_location; // u_r_tl
	GLint m_edges_tr_location; // u_r_tr
	GLint m_edges_bl_location; // u_r_bl
	GLint m_edges_br_location; // u_r_br

	GLuint compileShader(GLenum type, const char* source);
	void bindVAO();
	void unbindVAO();

public:
	// Two equal last stops make a gradient of two colors.
	static bool sameGradientStop(const gRGB& a, const gRGB& b);

	gAdvancedShader();
	~gAdvancedShader();

	bool init();
	void release(bool contextCurrent = true);
	void bind();

	bool isInitialized() const { return m_program_id != 0; }
	void setResolution(float width, float height);
	void setFramebufferResolution(float width, float height);

	// Coverage replacement starts and ends with blending disabled; other draws use the caller's blend state.
	// Covers the rectangle, or only the given triangles (x, y pairs) inside it, in one draw.
	void drawAdvancedRect(float x, float y, float width, float height, int radius, uint8_t edges, const std::vector<gRGB>& gradient_colors, uint8_t orientation, bool alphablend,
						  int gradient_full_size, float alpha, const gRGB& solid_color, int border_width = 0, const gRGB& border_color = gRGB(), bool replaceCoverage = false,
						  const float* vertices = nullptr, int vertex_count = 0);
};
