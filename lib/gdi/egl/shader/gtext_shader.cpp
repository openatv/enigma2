#include <lib/gdi/egl/shader/gtext_shader.h>
#include <lib/gdi/egl/gl_errors.h>
#include <lib/gdi/egl/gles_version.h>
#include <lib/base/eerror.h>

// ---------------------------------------------------------------------------
// GLES 3.0 shader sources
// Two vertex attributes: pos_uv (location 0) and color (location 1)
// ---------------------------------------------------------------------------
#if defined(HAVE_GLES3)
static const char *vertex_shader_es3 = R"(#version 300 es
    layout(location = 0) in vec4 pos_uv;
    layout(location = 1) in vec4 color;
    
    uniform mat4 u_projection;
    
    out vec2 v_uv;
    out vec4 v_color;
    
    void main() {
        gl_Position = u_projection * vec4(pos_uv.xy, 0.0, 1.0);
        v_uv    = pos_uv.zw;
        v_color = color;
    }
)";

static const char *fragment_shader_es3 = R"(#version 300 es
    precision mediump float;
    
    in vec2 v_uv;
    in vec4 v_color;
    
    uniform sampler2D u_texture;
    out vec4 frag_color;
    
    void main() {
        float mask = texture(u_texture, v_uv).r;
        frag_color = vec4(v_color.rgb, v_color.a * mask);
    }
)";
#endif

// ---------------------------------------------------------------------------
// GLES 2.0 shader sources
// Note: texture().r is replaced with texture2D().r; with GL_LUMINANCE the
// luminance value is replicated into r, g and b, so .r still returns the mask.
// ---------------------------------------------------------------------------
static const char *vertex_shader_es2 = R"(#version 100
    attribute vec4 pos_uv;
    attribute vec4 color;
    
    uniform mat4 u_projection;
    
    varying vec2 v_uv;
    varying vec4 v_color;
    
    void main() {
        gl_Position = u_projection * vec4(pos_uv.xy, 0.0, 1.0);
        v_uv    = pos_uv.zw;
        v_color = color;
    }
)";

static const char *fragment_shader_es2 = R"(#version 100
    precision mediump float;
    
    varying vec2 v_uv;
    varying vec4 v_color;
    
    uniform sampler2D u_texture;
    
    void main() {
        // In GL_LUMINANCE textures the single channel is replicated into r/g/b
        float mask = texture2D(u_texture, v_uv).r;
        gl_FragColor = vec4(v_color.rgb, v_color.a * mask);
    }
)";

// ---------------------------------------------------------------------------

gTextShader::gTextShader() : m_program_id(0) {}

gTextShader::~gTextShader() = default;

void gTextShader::release(bool contextCurrent) {
	if (contextCurrent && m_program_id)
		glDeleteProgram(m_program_id);
	m_program_id = 0;
	m_uniforms.reset();
}

GLuint gTextShader::compileShader(GLenum type, const char *source)
{
    GLuint shader = glCreateShader(type);
    if (!shader) {
        gles::takeErrors("create shader");
        eWarning("[gTextShader] failed to create shader type=0x%x", type);
        return 0;
    }
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);

    GLint success;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        GLchar info_log[512];
        glGetShaderInfoLog(shader, 512, nullptr, info_log);
        eWarning("[gTextShader] shader compilation failed: %s", info_log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

bool gTextShader::init()
{
    gles::takeErrors("before text shader init");
    gles::ShaderLocale shaderLocale;
    if (!shaderLocale.valid())
		return false;

#if defined(HAVE_GLES3)
    const char *vs_src = gles::isGLES3() ? vertex_shader_es3   : vertex_shader_es2;
    const char *fs_src = gles::isGLES3() ? fragment_shader_es3 : fragment_shader_es2;
#else
    const char *vs_src = vertex_shader_es2;
    const char *fs_src = fragment_shader_es2;
#endif

    GLuint vertex_shader   = compileShader(GL_VERTEX_SHADER,   vs_src);
    GLuint fragment_shader = compileShader(GL_FRAGMENT_SHADER, fs_src);

    if (!vertex_shader || !fragment_shader) {
        if (vertex_shader) glDeleteShader(vertex_shader);
        if (fragment_shader) glDeleteShader(fragment_shader);
        return false;
    }

    m_program_id = glCreateProgram();
    m_uniforms.reset();

    if (!gles::isGLES3()) {
        glBindAttribLocation(m_program_id, 0, "pos_uv");
        glBindAttribLocation(m_program_id, 1, "color");
    }

    glAttachShader(m_program_id, vertex_shader);
    glAttachShader(m_program_id, fragment_shader);
    glLinkProgram(m_program_id);

    glDeleteShader(vertex_shader);
    glDeleteShader(fragment_shader);

    GLint linked = GL_FALSE;
    glGetProgramiv(m_program_id, GL_LINK_STATUS, &linked);
    const GLenum linkError = gles::takeErrors("link program");
    if (!linked || linkError != GL_NO_ERROR) {
        GLchar infoLog[512] = {};
        glGetProgramInfoLog(m_program_id, sizeof(infoLog), nullptr, infoLog);
        eWarning("[gTextShader] program link failed: %s", infoLog);
        release();
        return false;
    }

    m_projection_location = glGetUniformLocation(m_program_id, "u_projection");
    m_texture_location    = glGetUniformLocation(m_program_id, "u_texture");
    if (m_projection_location < 0 || m_texture_location < 0) {
        eWarning("[gTextShader] missing text uniforms projection=%d texture=%d", m_projection_location, m_texture_location);
        release();
        return false;
    }

	if (gles::takeErrors("initialise text shader") != GL_NO_ERROR) {
		release();
        return false;
	}
	return true;
}

void gTextShader::bind()
{
    glUseProgram(m_program_id);
}

void gTextShader::setResolution(float width, float height)
{
    gles::takeErrors("before text projection");
    bind();
    float ortho[16] = {
        2.0f / width,  0.0f,           0.0f,  0.0f,
        0.0f,         -2.0f / height,  0.0f,  0.0f,
        0.0f,          0.0f,          -1.0f,  0.0f,
       -1.0f,          1.0f,           0.0f,  1.0f
    };
    glUniformMatrix4fv(m_projection_location, 1, GL_FALSE, ortho);
    gles::takeErrors("set text projection");
}

void gTextShader::setFramebufferResolution(float width, float height) {
	bind();
	float ortho[16] = {2.0f / width, 0.0f, 0.0f, 0.0f, 0.0f, 2.0f / height, 0.0f, 0.0f, 0.0f, 0.0f, -1.0f, 0.0f, -1.0f, -1.0f, 0.0f, 1.0f};
	glUniformMatrix4fv(m_projection_location, 1, GL_FALSE, ortho);
}

void gTextShader::drawGlyph(float x, float y, const glyph_uv& uv, float r, float g, float b, float a)
{
    float w = (float)uv.width;
    float h = (float)uv.height;

    // 6 vertices × 8 floats: x, y, u, v, r, g, b, a
    float vertices[48] = {
        x,     y,     uv.u0, uv.v0, r, g, b, a,
        x,     y + h, uv.u0, uv.v1, r, g, b, a,
        x + w, y,     uv.u1, uv.v0, r, g, b, a,
        x + w, y,     uv.u1, uv.v0, r, g, b, a,
        x,     y + h, uv.u0, uv.v1, r, g, b, a,
        x + w, y + h, uv.u1, uv.v1, r, g, b, a
    };

    drawBatch(vertices, 48);
}

void gTextShader::drawBatch(const float* vertices, size_t float_count)
{
    drawBatchChecked(vertices, float_count);
}

bool gTextShader::drawBatchChecked(const float* vertices, size_t float_count)
{
    if (!vertices || !float_count)
        return true;

    gles::takeErrors("before text batch");
    bind();
    m_uniforms.uniform1i(m_texture_location, 0);
    if (gles::takeErrors("bind text program") != GL_NO_ERROR)
        return false;

	// Client memory, not a VBO: VC5 blocks a buffer update until every
	// submitted job that reads the buffer has finished.
	const GLsizei stride = 8 * sizeof(float);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, stride, vertices);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, stride, vertices + 4);
	glEnableVertexAttribArray(1);
	glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(float_count / 8));
	const bool success = gles::takeErrors("draw text batch") == GL_NO_ERROR;
	glDisableVertexAttribArray(0);
	glDisableVertexAttribArray(1);
	return success;
}
