#include <lib/gdi/egl/shader/gtexture_shader.h>
#include <lib/gdi/egl/gles_version.h>
#include <lib/base/eerror.h>

#include <algorithm>
#include <iterator>

// ---------------------------------------------------------------------------
// GLES 3.0 shader sources
// ---------------------------------------------------------------------------
#if defined(HAVE_GLES3)
static const char *vertex_shader_es3 = R"(#version 300 es
    layout(location = 0) in vec4 pos_uv;
    uniform mat4 u_projection;
    out vec2 v_uv;
    out vec2 v_pos;
    void main() {
        gl_Position = u_projection * vec4(pos_uv.xy, 0.0, 1.0);
        v_uv  = pos_uv.zw;
        v_pos = pos_uv.xy;
    }
)";

static const char *fragment_shader_es3 = R"(#version 300 es
    precision mediump float;
    
    in vec2 v_uv;
    in vec2 v_pos;
    out vec4 frag_color;
    
    uniform sampler2D u_texture;
    uniform sampler2D u_previous_texture;
    uniform float u_transition;
    uniform int u_current_premultiplied;
    uniform int u_previous_premultiplied;
    uniform float u_global_alpha;
    uniform int u_alpha_test;
    uniform int u_luma_texture;
    uniform int u_output_bgra;
    
    uniform vec4 u_rect_size;
    uniform vec2 u_rect_scale;
    uniform float u_radius;
    uniform int u_edges;

    float cornerCoverage(float r, vec2 d) {
        if (r <= 0.0)
            return 1.0;
        float dist = length(d) - r;
        return clamp(0.5 - dist, 0.0, 1.0);
    }

    float roundedCoverage(vec2 local) {
        float w = u_rect_size.z;
        float h = u_rect_size.w;
        float r = min(u_radius, min(w, h) * 0.5);
        float c = 1.0;
        if ((u_edges & 1) != 0 && local.x < r && local.y < r)
            c = cornerCoverage(r, vec2(r - local.x, r - local.y));
        else if ((u_edges & 2) != 0 && local.x > w - r && local.y < r)
            c = cornerCoverage(r, vec2(local.x - (w - r), r - local.y));
        else if ((u_edges & 4) != 0 && local.x < r && local.y > h - r)
            c = cornerCoverage(r, vec2(r - local.x, local.y - (h - r)));
        else if ((u_edges & 8) != 0 && local.x > w - r && local.y > h - r)
            c = cornerCoverage(r, vec2(local.x - (w - r), local.y - (h - r)));
        return c;
    }

    void main() {
        float coverage = 1.0;
        if (u_radius > 0.0) {
            coverage = roundedCoverage((v_pos - u_rect_size.xy) * u_rect_scale);
            if (coverage <= 0.0)
                discard;
        }

        vec4 tex_color = texture(u_texture, v_uv);
        if (u_transition < 1.0) {
            vec4 previous = texture(u_previous_texture, v_uv);
            float alpha = mix(previous.a, tex_color.a, u_transition);
            vec3 premultiplied = mix(u_previous_premultiplied == 1 ? previous.rgb : previous.rgb * previous.a, u_current_premultiplied == 1 ? tex_color.rgb : tex_color.rgb * tex_color.a, u_transition);
            tex_color = vec4(alpha > 0.0001 ? premultiplied / alpha : vec3(0.0), alpha);
        }
        else if (u_current_premultiplied == 1 && tex_color.a > 0.0001)
            tex_color.rgb /= tex_color.a;
        if (u_luma_texture == 1)
            tex_color = vec4(tex_color.r, tex_color.r, tex_color.r, tex_color.a);
        if ((u_alpha_test == 1 && tex_color.a < 0.5) || (u_alpha_test == 2 && tex_color.a <= 0.0)) discard;
        frag_color = vec4(u_output_bgra == 1 ? tex_color.bgr : tex_color.rgb, tex_color.a * u_global_alpha * coverage);
    }
)";

// Copies a texture of the viewport's size texel for texel: one triangle covers
// the viewport, and integer fetches avoid the rounding of interpolated mediump
// coordinates. Kept apart from the general shader, whose branches cost several
// milliseconds per full-screen pass on VC5.
static const char *copy_vertex_shader_es3 = R"(#version 300 es
    void main() {
        gl_Position = vec4(float((gl_VertexID & 1) << 2) - 1.0, float((gl_VertexID & 2) << 1) - 1.0, 0.0, 1.0);
    }
)";

static const char *copy_fragment_shader_es3 = R"(#version 300 es
    precision mediump float;
    uniform mediump sampler2D u_texture; // samplers default to lowp
    uniform ivec2 u_origin;
    out vec4 frag_color;
    void main() {
        frag_color = texelFetch(u_texture, ivec2(gl_FragCoord.xy) - u_origin, 0);
    }
)";

static const char *clip_fragment_shader_es3 = R"(#version 300 es
    precision highp float;
    in vec2 v_uv;
    in vec2 v_pos;
    uniform mediump sampler2D u_texture;
    uniform vec4 u_first;
    uniform vec4 u_second;
    uniform vec4 u_radii; // top left, top right, bottom left, bottom right
    out vec4 frag_color;

    // Distance to the rounded outline, negative inside.
    float outline(vec4 rect) {
        vec2 center = rect.zw * 0.5;
        vec2 p = v_pos - rect.xy - center;
        float r = p.x < 0.0 ? (p.y < 0.0 ? u_radii.x : u_radii.z) : (p.y < 0.0 ? u_radii.y : u_radii.w);
        r = min(r, min(center.x, center.y));
        vec2 d = abs(p) - center + r;
        return min(max(d.x, d.y), 0.0) + length(max(d, 0.0)) - r;
    }

    void main() {
        // Leaves out the antialiased edge pixels; -0.5 is the outermost full pixel.
        if (max(outline(u_first), outline(u_second)) > -0.45)
            discard;
        frag_color = texture(u_texture, v_uv);
    }
)";
#endif

// ---------------------------------------------------------------------------
// GLES 2.0 shader sources
// ---------------------------------------------------------------------------
static const char *vertex_shader_es2 = R"(#version 100
    attribute vec4 pos_uv;
    uniform mat4 u_projection;
    varying vec2 v_uv;
    varying vec2 v_pos;
    void main() {
        gl_Position = u_projection * vec4(pos_uv.xy, 0.0, 1.0);
        v_uv  = pos_uv.zw;
        v_pos = pos_uv.xy;
    }
)";

static const char *fragment_shader_es2 = R"(#version 100
    precision mediump float;
    
    varying vec2 v_uv;
    varying vec2 v_pos;
    
    uniform sampler2D u_texture;
    uniform sampler2D u_previous_texture;
    uniform float u_transition;
    uniform int u_current_premultiplied;
    uniform int u_previous_premultiplied;
    uniform float u_global_alpha;
    uniform int u_alpha_test;
    uniform int u_luma_texture;
    uniform int u_output_bgra;
    
    uniform vec4 u_rect_size;
    uniform vec2 u_rect_scale;
    uniform float u_radius;
    // Per-corner radii (GLSL ES 1.00 has no bitwise ops on integers)
    uniform float u_r_tl;
    uniform float u_r_tr;
    uniform float u_r_bl;
    uniform float u_r_br;

    float cornerCoverage(float r, vec2 d) {
        if (r <= 0.0)
            return 1.0;
        float dist = length(d) - r;
        return clamp(0.5 - dist, 0.0, 1.0);
    }

    float roundedCoverage(vec2 local) {
        float w = u_rect_size.z;
        float h = u_rect_size.w;
        float max_r = min(w, h) * 0.5;
        float r_tl = min(u_r_tl, max_r);
        float r_tr = min(u_r_tr, max_r);
        float r_bl = min(u_r_bl, max_r);
        float r_br = min(u_r_br, max_r);
        float c = 1.0;
        if (local.x < r_tl && local.y < r_tl)
            c = cornerCoverage(r_tl, vec2(r_tl - local.x, r_tl - local.y));
        else if (local.x > w - r_tr && local.y < r_tr)
            c = cornerCoverage(r_tr, vec2(local.x - (w - r_tr), r_tr - local.y));
        else if (local.x < r_bl && local.y > h - r_bl)
            c = cornerCoverage(r_bl, vec2(r_bl - local.x, local.y - (h - r_bl)));
        else if (local.x > w - r_br && local.y > h - r_br)
            c = cornerCoverage(r_br, vec2(local.x - (w - r_br), local.y - (h - r_br)));
        return c;
    }

    void main() {
        float coverage = 1.0;
        if (u_radius > 0.0) {
            coverage = roundedCoverage((v_pos - u_rect_size.xy) * u_rect_scale);
            if (coverage <= 0.0)
                discard;
        }

        vec4 tex_color = texture2D(u_texture, v_uv);
        if (u_transition < 1.0) {
            vec4 previous = texture2D(u_previous_texture, v_uv);
            float alpha = mix(previous.a, tex_color.a, u_transition);
            vec3 premultiplied = mix(u_previous_premultiplied == 1 ? previous.rgb : previous.rgb * previous.a, u_current_premultiplied == 1 ? tex_color.rgb : tex_color.rgb * tex_color.a, u_transition);
            tex_color = vec4(alpha > 0.0001 ? premultiplied / alpha : vec3(0.0), alpha);
        }
        else if (u_current_premultiplied == 1 && tex_color.a > 0.0001)
            tex_color.rgb /= tex_color.a;
        if (u_luma_texture == 1)
            tex_color = vec4(tex_color.r, tex_color.r, tex_color.r, tex_color.a);
        if ((u_alpha_test == 1 && tex_color.a < 0.5) || (u_alpha_test == 2 && tex_color.a <= 0.0)) discard;
        gl_FragColor = vec4(u_output_bgra == 1 ? tex_color.bgr : tex_color.rgb, tex_color.a * u_global_alpha * coverage);
    }
)";

static const char *clip_fragment_shader_es2 = R"(#version 100
#ifdef GL_FRAGMENT_PRECISION_HIGH
    precision highp float;
#else
    precision mediump float;
#endif
    varying vec2 v_uv;
    varying vec2 v_pos;
    uniform sampler2D u_texture;
    uniform vec4 u_first;
    uniform vec4 u_second;
    uniform vec4 u_radii; // top left, top right, bottom left, bottom right

    // Distance to the rounded outline, negative inside.
    float outline(vec4 rect) {
        vec2 center = rect.zw * 0.5;
        vec2 p = v_pos - rect.xy - center;
        float r = p.x < 0.0 ? (p.y < 0.0 ? u_radii.x : u_radii.z) : (p.y < 0.0 ? u_radii.y : u_radii.w);
        r = min(r, min(center.x, center.y));
        vec2 d = abs(p) - center + r;
        return min(max(d.x, d.y), 0.0) + length(max(d, 0.0)) - r;
    }

    void main() {
        // Leaves out the antialiased edge pixels; -0.5 is the outermost full pixel.
        if (max(outline(u_first), outline(u_second)) > -0.45)
            discard;
        gl_FragColor = texture2D(u_texture, v_uv);
    }
)";

// ---------------------------------------------------------------------------

gTextureShader::gTextureShader() : m_program_id(0), m_vbo(0), m_copy_program_id(0), m_copy_origin_location(-1), m_clip_program_id(0)
{
}

gTextureShader::~gTextureShader() = default;

void gTextureShader::release(bool contextCurrent)
{
    if (contextCurrent && m_vbo)
        glDeleteBuffers(1, &m_vbo);
    if (contextCurrent && m_program_id)
        glDeleteProgram(m_program_id);
    if (contextCurrent && m_copy_program_id)
        glDeleteProgram(m_copy_program_id);
    if (contextCurrent && m_clip_program_id)
        glDeleteProgram(m_clip_program_id);
    m_vbo = 0;
    m_program_id = 0;
    m_copy_program_id = 0;
    m_clip_program_id = 0;
    m_uniforms.reset();
}

GLuint gTextureShader::compileShader(GLenum type, const char *source)
{
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);

    GLint success;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        GLchar info_log[512];
        glGetShaderInfoLog(shader, 512, nullptr, info_log);
        eDebug("[gTextureShader] compilation failed: %s", info_log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

bool gTextureShader::init()
{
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
        glDeleteShader(vertex_shader);
        glDeleteShader(fragment_shader);
        return false;
    }

    m_program_id = glCreateProgram();
    m_uniforms.reset();

    if (!gles::isGLES3()) {
        glBindAttribLocation(m_program_id, 0, "pos_uv");
    }

    glAttachShader(m_program_id, vertex_shader);
    glAttachShader(m_program_id, fragment_shader);
    glLinkProgram(m_program_id);

    glDeleteShader(vertex_shader);
    glDeleteShader(fragment_shader);

    m_projection_location  = glGetUniformLocation(m_program_id, "u_projection");
    m_texture_location     = glGetUniformLocation(m_program_id, "u_texture");
    m_alpha_location       = glGetUniformLocation(m_program_id, "u_global_alpha");
    m_alpha_test_location  = glGetUniformLocation(m_program_id, "u_alpha_test");
    m_luma_texture_location = glGetUniformLocation(m_program_id, "u_luma_texture");
    m_output_bgra_location = glGetUniformLocation(m_program_id, "u_output_bgra");
    previousTextureLocation = glGetUniformLocation(m_program_id, "u_previous_texture");
    transitionLocation = glGetUniformLocation(m_program_id, "u_transition");
    currentPremultipliedLocation = glGetUniformLocation(m_program_id, "u_current_premultiplied");
    previousPremultipliedLocation = glGetUniformLocation(m_program_id, "u_previous_premultiplied");
    m_rect_size_location   = glGetUniformLocation(m_program_id, "u_rect_size");
    m_rect_scale_location  = glGetUniformLocation(m_program_id, "u_rect_scale");
    m_radius_location      = glGetUniformLocation(m_program_id, "u_radius");
    m_edges_location       = glGetUniformLocation(m_program_id, "u_edges");

    if (!gles::isGLES3()) {
        m_edges_tl_location = glGetUniformLocation(m_program_id, "u_r_tl");
        m_edges_tr_location = glGetUniformLocation(m_program_id, "u_r_tr");
        m_edges_bl_location = glGetUniformLocation(m_program_id, "u_r_bl");
        m_edges_br_location = glGetUniformLocation(m_program_id, "u_r_br");
    }

    glGenBuffers(1, &m_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    // 6 vertices × 4 floats (x, y, u, v)
    glBufferData(GL_ARRAY_BUFFER, sizeof(float) * 6 * 4, nullptr, GL_DYNAMIC_DRAW);
    
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    initCopyProgram();
    initClipProgram();
    return true;
}

void gTextureShader::initClipProgram()
{
#if defined(HAVE_GLES3)
    const char *vertex_source = gles::isGLES3() ? vertex_shader_es3 : vertex_shader_es2;
    const char *fragment_source = gles::isGLES3() ? clip_fragment_shader_es3 : clip_fragment_shader_es2;
#else
    const char *vertex_source = vertex_shader_es2;
    const char *fragment_source = clip_fragment_shader_es2;
#endif
    GLuint vertex_shader = compileShader(GL_VERTEX_SHADER, vertex_source);
    GLuint fragment_shader = compileShader(GL_FRAGMENT_SHADER, fragment_source);
    if (vertex_shader && fragment_shader) {
        GLuint program = glCreateProgram();
        glAttachShader(program, vertex_shader);
        glAttachShader(program, fragment_shader);
        glBindAttribLocation(program, 0, "pos_uv");
        glLinkProgram(program);
        GLint linked = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if (linked) {
            m_clip_program_id = program;
            m_clip_projection_location = glGetUniformLocation(program, "u_projection");
            m_clip_first_location = glGetUniformLocation(program, "u_first");
            m_clip_second_location = glGetUniformLocation(program, "u_second");
            m_clip_radii_location = glGetUniformLocation(program, "u_radii");
            glUseProgram(program);
            glUniform1i(glGetUniformLocation(program, "u_texture"), 0);
        } else
            glDeleteProgram(program);
    }
    if (vertex_shader)
        glDeleteShader(vertex_shader);
    if (fragment_shader)
        glDeleteShader(fragment_shader);
    if (!m_clip_program_id)
        eDebug("[gTextureShader] clipped copy program unavailable");
}

bool gTextureShader::drawClippedCopy(const eRect& dest, GLuint texture_id, float u0, float v0, float u1, float v1, const gRoundedClip& clip)
{
    if (!m_clip_program_id)
        return false;
    glUseProgram(m_clip_program_id);
    glUniformMatrix4fv(m_clip_projection_location, 1, GL_FALSE, m_projection);
    glUniform4f(m_clip_first_location, clip.first.x(), clip.first.y(), clip.first.width(), clip.first.height());
    glUniform4f(m_clip_second_location, clip.second.x(), clip.second.y(), clip.second.width(), clip.second.height());
    glUniform4f(m_clip_radii_location, (clip.edges & 1) ? clip.radius : 0, (clip.edges & 2) ? clip.radius : 0, (clip.edges & 4) ? clip.radius : 0, (clip.edges & 8) ? clip.radius : 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture_id);
    glDisable(GL_BLEND);
    drawQuad(dest.x(), dest.y(), dest.width(), dest.height(), u0, v0, u1, v1);
    return true;
}

void gTextureShader::initCopyProgram()
{
#if defined(HAVE_GLES3)
    if (!gles::isGLES3())
        return;
    GLuint vertex_shader = compileShader(GL_VERTEX_SHADER, copy_vertex_shader_es3);
    GLuint fragment_shader = compileShader(GL_FRAGMENT_SHADER, copy_fragment_shader_es3);
    if (vertex_shader && fragment_shader) {
        GLuint program = glCreateProgram();
        glAttachShader(program, vertex_shader);
        glAttachShader(program, fragment_shader);
        glLinkProgram(program);
        GLint linked = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if (linked) {
            m_copy_program_id = program;
            m_copy_origin_location = glGetUniformLocation(program, "u_origin");
            glUseProgram(program);
            glUniform1i(glGetUniformLocation(program, "u_texture"), 0);
        } else
            glDeleteProgram(program);
    }
    if (vertex_shader)
        glDeleteShader(vertex_shader);
    if (fragment_shader)
        glDeleteShader(fragment_shader);
    if (!m_copy_program_id)
        eDebug("[gTextureShader] frame copy program unavailable");
#endif
}

bool gTextureShader::drawFrameCopy(GLuint texture_id, int origin_x, int origin_y)
{
#if defined(HAVE_GLES3)
    if (!m_copy_program_id)
        return false;
    glUseProgram(m_copy_program_id);
    glUniform2i(m_copy_origin_location, origin_x, origin_y);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture_id);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    return true;
#else
    (void)texture_id;
    (void)origin_x;
    (void)origin_y;
    return false;
#endif
}

void gTextureShader::bind()
{
    glUseProgram(m_program_id);
}

void gTextureShader::bindVAO()
{
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
}

void gTextureShader::unbindVAO()
{
    glDisableVertexAttribArray(0);
}

void gTextureShader::setProjection(float width, float height, bool y_up)
{
    const float projection[16] = {
        2.0f / width, 0.0f, 0.0f, 0.0f,
        0.0f, (y_up ? 2.0f : -2.0f) / height, 0.0f, 0.0f,
        0.0f, 0.0f, -1.0f, 0.0f,
        -1.0f, y_up ? -1.0f : 1.0f, 0.0f, 1.0f
    };
    std::copy(std::begin(projection), std::end(projection), m_projection);
    bind();
    glUniformMatrix4fv(m_projection_location, 1, GL_FALSE, m_projection);
}

void gTextureShader::setResolution(float width, float height)
{
    setProjection(width, height, false);
}

void gTextureShader::setFramebufferResolution(float width, float height)
{
    setProjection(width, height, true);
}

void gTextureShader::drawTexture(float x, float y, float width, float height, GLuint texture_id, float global_alpha, float radius, uint8_t edges, float u0, float v0, float u1, float v1, int alpha_test,
								 bool luma_texture, float mask_x, float mask_y, float mask_width, float mask_height, bool output_bgra, GLuint previousTexture, float transition, bool currentPremultiplied, bool previousPremultiplied,
								 float mask_scale_x, float mask_scale_y)
{
    bind();
    
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture_id);
    m_uniforms.uniform1i(m_texture_location, 0);
    m_uniforms.uniform1i(previousTextureLocation, 1);
    m_uniforms.uniform1f(m_alpha_location, global_alpha);
    m_uniforms.uniform1i(m_alpha_test_location, alpha_test);
    m_uniforms.uniform1i(m_luma_texture_location, luma_texture ? 1 : 0);
    m_uniforms.uniform1i(m_output_bgra_location, output_bgra ? 1 : 0);
    GLint previousBinding = 0;
    m_uniforms.uniform1f(transitionLocation, previousTexture ? transition : 1.0f);
    m_uniforms.uniform1i(currentPremultipliedLocation, currentPremultiplied ? 1 : 0);
    m_uniforms.uniform1i(previousPremultipliedLocation, previousPremultiplied ? 1 : 0);
    if (previousTexture) {
        glActiveTexture(GL_TEXTURE1);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousBinding);
        glBindTexture(GL_TEXTURE_2D, previousTexture);
        glActiveTexture(GL_TEXTURE0);
    }
    
	if (mask_width <= 0.0f || mask_height <= 0.0f) {
		mask_x = x;
		mask_y = y;
		mask_width = width;
		mask_height = height;
	}

    m_uniforms.uniform4f(m_rect_size_location, mask_x, mask_y, mask_width, mask_height);
    m_uniforms.uniform2f(m_rect_scale_location, mask_scale_x, mask_scale_y);
    m_uniforms.uniform1f(m_radius_location, radius);

    if (gles::isGLES3()) {
        m_uniforms.uniform1i(m_edges_location, (int)edges);
    } else {
        m_uniforms.uniform1f(m_edges_tl_location, (edges & 1) ? radius : 0.0f);
        m_uniforms.uniform1f(m_edges_tr_location, (edges & 2) ? radius : 0.0f);
        m_uniforms.uniform1f(m_edges_bl_location, (edges & 4) ? radius : 0.0f);
        m_uniforms.uniform1f(m_edges_br_location, (edges & 8) ? radius : 0.0f);
    }

    drawQuad(x, y, width, height, u0, v0, u1, v1);
    if (previousTexture) {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, previousBinding);
        glActiveTexture(GL_TEXTURE0);
    }
}

void gTextureShader::drawQuad(float x, float y, float width, float height, float u0, float v0, float u1, float v1)
{
    // x, y, u, v
    float vertices[24] = {
        x,         y,          u0, v0,
        x,         y + height, u0, v1,
        x + width, y,          u1, v0,
        x + width, y,          u1, v0,
        x,         y + height, u0, v1,
        x + width, y + height, u1, v1
    };

    bindVAO();
    // Keep this bind: Mali-G52 drivers draw slower without it.
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(vertices), vertices);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    unbindVAO();
}
