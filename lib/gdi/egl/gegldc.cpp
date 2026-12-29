#include <lib/base/eerror.h>
#include <lib/base/init.h>
#include <lib/base/init_num.h>
#include <lib/base/modelinformation.h>
#include <lib/gdi/egl/ganimationstyles.h>
#include <lib/gdi/egl/gegldc.h>
#include <lib/gdi/egl/gl_errors.h>
#include <lib/gdi/egl/gles_version.h>
#include <lib/gdi/fb.h>
#include <lib/gdi/ganimation.h>
#ifdef ENABLE_GLES_TESTLAB
#include <lib/gdi/grendertest.h>
#endif
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <vector>
#ifdef DREAMNEXTGEN
#include <lib/gdi/dreamge2d.h>
#endif
#if defined(DREAMNEXTGEN) || defined(HAVE_AMLOGIC_FBDEV)
#include <lib/gdi/egl/platform/amlogic/amlogic_window_provider.h>
#endif
#ifdef HAVE_DREAMBCM_EGL
#include <lib/gdi/egl/gswapvsyncsource.h>
#endif
#ifdef DREAMNEXTGEN
#include <lib/gdi/egl/platform/amlogic/amlogic_vsync_source.h>
#endif
#ifdef HAVE_VUPLUS_EGL
#include <lib/gdi/egl/platform/vuplus/vuplus_window_provider.h>
#endif
#ifdef HAVE_VUPLUS_MIPSEL_EGL
#include <lib/gdi/egl/platform/vuplus_mips/vuplus_mips_window_provider.h>
#endif
#ifdef HAVE_NXPL_EGL
#include <lib/gdi/egl/platform/nxpl/nxpl_window_provider.h>
#endif
#ifdef HAVE_V3DPLATFORM_EGL
#include <lib/gdi/egl/platform/v3dplatform/v3dplatform_window_provider.h>
#endif
#ifdef HAVE_HISILICON_EGL
#include <lib/gdi/egl/platform/hisilicon/hisilicon_window_provider.h>
#endif
#ifdef HAVE_DREAMBCM_EGL
#include <lib/gdi/egl/platform/dreambcm/dreambcm_window_provider.h>
#endif
#ifdef HAVE_LIBSDL
#include <lib/gdi/egl/platform/sdl/sdl_vsync_source.h>
#include <lib/gdi/egl/platform/sdl/sdl_window_provider.h>
#endif

#ifndef EGL_OPENGL_ES3_BIT_KHR
#define EGL_OPENGL_ES3_BIT_KHR 0x00000040
#endif
#ifndef EGL_SWAP_BEHAVIOR
#define EGL_SWAP_BEHAVIOR 0x3093
#endif
#ifndef EGL_BUFFER_PRESERVED
#define EGL_BUFFER_PRESERVED 0x3094
#endif
#ifndef EGL_BUFFER_DESTROYED
#define EGL_BUFFER_DESTROYED 0x3095
#endif
#ifndef EGL_SWAP_BEHAVIOR_PRESERVED_BIT
#define EGL_SWAP_BEHAVIOR_PRESERVED_BIT 0x0400
#endif

static bool hasExtension(const char* extensions, const char* name) {
	if (!extensions || !name || !*name)
		return false;

	const char* start = extensions;
	const size_t name_len = strlen(name);
	while ((start = strstr(start, name))) {
		const char before = start == extensions ? ' ' : *(start - 1);
		const char after = *(start + name_len);
		if ((before == ' ' || before == '\0') && (after == ' ' || after == '\0'))
			return true;
		start += name_len;
	}
	return false;
}

static bool e2eglForceDestroyedSwap() {
#if defined(HAVE_V3DPLATFORM_EGL) || defined(HAVE_NXPL_EGL) || defined(HAVE_VUPLUS_EGL) || defined(HAVE_VUPLUS_MIPSEL_EGL)
	return true;
#else
	return false;
#endif
}

static std::string e2eglReadTextFile(const char* filename) {
	std::ifstream file(filename);
	std::string value;
	if (file.good())
		std::getline(file, value);
	return value;
}

#if defined(HAVE_NXPL_EGL) && defined(E2EGL_NXPL_SYNC_FB_DST)
static bool e2eglWriteHexProc(const char* filename, int value)
{
	int fd = open(filename, O_WRONLY | O_TRUNC);
	if (fd < 0)
		return false;

	char buf[32];
	const int len = snprintf(buf, sizeof(buf), "%08x\n", value);
	const bool ok = len > 0 && write(fd, buf, len) == len;
	close(fd);
	return ok;
}

static bool e2eglWriteIntProc(const char* filename, int value)
{
	int fd = open(filename, O_WRONLY | O_TRUNC);
	if (fd < 0)
		return false;

	char buf[32];
	const int len = snprintf(buf, sizeof(buf), "%d\n", value);
	const bool ok = len > 0 && write(fd, buf, len) == len;
	close(fd);
	return ok;
}

// The driver expects the fb destination in a 720x576 space, independent of the OSD resolution.
static void e2eglSyncNxplFramebufferDestination(int left, int top, int width, int height, int logicalWidth, int logicalHeight)
{
	if (width < 1 || height < 1 || logicalWidth < 1 || logicalHeight < 1)
		return;

	static const char* dst_left = "/proc/stb/fb/dst_left";
	static const char* dst_top = "/proc/stb/fb/dst_top";
	static const char* dst_width = "/proc/stb/fb/dst_width";
	static const char* dst_height = "/proc/stb/fb/dst_height";
	static const char* dst_apply = "/proc/stb/fb/dst_apply";
	if (access(dst_left, W_OK) || access(dst_top, W_OK) || access(dst_width, W_OK) || access(dst_height, W_OK))
		return;

	const int dstLeft = left * 720 / logicalWidth;
	const int dstTop = top * 576 / logicalHeight;
	const int dstWidth = width * 720 / logicalWidth;
	const int dstHeight = height * 576 / logicalHeight;
	const bool ok = e2eglWriteHexProc(dst_left, dstLeft) &&
	                e2eglWriteHexProc(dst_top, dstTop) &&
	                e2eglWriteHexProc(dst_width, dstWidth) &&
	                e2eglWriteHexProc(dst_height, dstHeight);
	if (ok && !access(dst_apply, W_OK))
		e2eglWriteIntProc(dst_apply, 1);

	eDebug("[gEGLDC] NXPL framebuffer OSD destination %s logical=%d,%d %dx%d of %dx%d dst=%d,%d %dx%d",
		ok ? "synced" : "sync failed", left, top, width, height, logicalWidth, logicalHeight, dstLeft, dstTop, dstWidth, dstHeight);
}
#endif

#ifdef HAVE_HISILICON_EGL
static std::string e2eglReadWholeFile(const char* filename) {
	std::ifstream file(filename);
	if (!file.good())
		return std::string();
	return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

static bool e2eglExtractXmlAttribute(const std::string& tag, const char* name, std::string& value) {
	const std::string key(name);
	size_t pos = tag.find(key);
	if (pos != std::string::npos) {
		const size_t after_key = pos + key.size();
		size_t eq = tag.find('=', after_key);
		if (eq == std::string::npos)
			return false;
		size_t quote = tag.find_first_of("\"'", eq + 1);
		if (quote == std::string::npos)
			return false;
		const char quote_char = tag[quote];
		const size_t end = tag.find(quote_char, quote + 1);
		if (end == std::string::npos)
			return false;
		value = tag.substr(quote + 1, end - quote - 1);
		return true;
	}
	return false;
}

static bool e2eglExtractXmlIntAttribute(const std::string& tag, const char* name, int& value) {
	std::string text;
	if (!e2eglExtractXmlAttribute(tag, name, text))
		return false;
	value = atoi(text.c_str());
	return value > 0;
}

static bool e2eglReadSkinResolution(const std::string& skin_file, int& width, int& height, int& bpp, int level = 0) {
	const std::string skin = e2eglReadWholeFile(skin_file.c_str());
	if (skin.empty())
		return false;

	const size_t resolution_start = skin.find("<resolution");
	if (resolution_start == std::string::npos) {
		// Skins like MetrixHD keep the resolution in an included file.
		if (level >= 3)
			return false;
		for (size_t include_start = skin.find("<include"); include_start != std::string::npos; include_start = skin.find("<include", include_start + 1)) {
			const size_t include_end = skin.find('>', include_start);
			if (include_end == std::string::npos)
				break;
			std::string filename;
			if (!e2eglExtractXmlAttribute(skin.substr(include_start, include_end - include_start + 1), "filename", filename) || filename.empty())
				continue;
			if (filename[0] != '/')
				filename = skin_file.substr(0, skin_file.rfind('/') + 1) + filename;
			if (e2eglReadSkinResolution(filename, width, height, bpp, level + 1))
				return true;
		}
		return false;
	}
	const size_t resolution_end = skin.find('>', resolution_start);
	if (resolution_end == std::string::npos)
		return false;

	const std::string tag = skin.substr(resolution_start, resolution_end - resolution_start + 1);
	int xres = 0, yres = 0, depth = 32;
	if (!e2eglExtractXmlIntAttribute(tag, "xres", xres) || !e2eglExtractXmlIntAttribute(tag, "yres", yres))
		return false;
	e2eglExtractXmlIntAttribute(tag, "bpp", depth);

	if (!((xres == 720 && yres == 576) || (xres == 1280 && yres == 720) || (xres == 1920 && yres == 1080) || (xres == 2560 && yres == 1440)))
		return false;

	width = xres;
	height = yres;
	bpp = depth > 0 ? depth : 32;
	return true;
}

static bool e2eglReadSkinResolutionFromValue(std::string skin, int& width, int& height, int& bpp) {
	skin.erase(std::remove(skin.begin(), skin.end(), '\r'), skin.end());
	skin.erase(std::remove(skin.begin(), skin.end(), '\n'), skin.end());
	if (skin.empty())
		return false;

	if (skin[0] == '/')
		return e2eglReadSkinResolution(skin, width, height, bpp);

	return e2eglReadSkinResolution(std::string("/usr/share/enigma2/") + skin, width, height, bpp);
}

static bool e2eglReadConfiguredSkinResolution(int& width, int& height, int& bpp) {
	std::ifstream settings("/etc/enigma2/settings");
	std::string line;
	while (settings.good() && std::getline(settings, line)) {
		const char* prefix = "config.skin.primary_skin=";
		if (line.find(prefix) != 0)
			continue;

		if (e2eglReadSkinResolutionFromValue(line.substr(strlen(prefix)), width, height, bpp))
			return true;
		break;
	}

	if (e2eglReadSkinResolutionFromValue("MetrixHD/skin.xml", width, height, bpp))
		return true;

	return e2eglReadSkinResolutionFromValue("skin_default/skin.xml", width, height, bpp);
}
#endif

static bool e2eglNeedsLegacyNxplSurface(const std::string& value) {
	return value == "hd2400" || value == "mutant2400" || value == "quadbox2400" ||
	       value == "triplex" ||
	       value == "et10000" ||
	       value == "formuler1" || value == "formuler1tc" || value == "f1";
}

static bool e2eglNxplUseVideoModeSurface() {
#if defined(HAVE_VUPLUS_EGL)
	return true;
#elif defined(HAVE_NXPL_EGL)
	static int use = -1;
	if (use < 0) {
		const std::string machine = eModelInformation::getInstance().getValue("machinebuild");
		const std::string boxtype = e2eglReadTextFile("/proc/stb/info/boxtype");
		use = e2eglNeedsLegacyNxplSurface(machine) || e2eglNeedsLegacyNxplSurface(boxtype);
	}
	return use != 0;
#else
	return false;
#endif
}

static bool e2eglRequiresNativeWindow()
{
#ifdef HAVE_DREAMBCM_EGL
	return false;
#else
	return true;
#endif
}

static bool e2eglVideoModeToSize(std::string mode, int& width, int& height) {
	mode.erase(std::remove(mode.begin(), mode.end(), '\n'), mode.end());
	mode.erase(std::remove(mode.begin(), mode.end(), '\r'), mode.end());
	if (mode.find("smpte") == 0) {
		width = 4096;
		height = 2160;
		return true;
	}
	if (mode.find("2160") != std::string::npos) {
		width = 3840;
		height = 2160;
		return true;
	}
	if (mode.find("1080") != std::string::npos) {
		width = 1920;
		height = 1080;
		return true;
	}
	if (mode.find("720") != std::string::npos) {
		width = 1280;
		height = 720;
		return true;
	}
	if (mode.find("576") != std::string::npos || mode == "pal" || mode == "pal60") {
		width = 720;
		height = 576;
		return true;
	}
	if (mode.find("480") != std::string::npos || mode == "ntsc") {
		width = 720;
		height = 480;
		return true;
	}
	return false;
}

static void e2eglLimitVuplusNativeSurfaceSize(int& width, int& height) {
#ifdef HAVE_VUPLUS_EGL
	// Vu+ 4K renders WQHD skins logically, while its NXPL OSD window stays at 1080p.
	if (width > 1920 || height > 1080) {
		width = 1920;
		height = 1080;
	}
#else
	(void)width;
	(void)height;
#endif
}

static const char E2EGL_CAPTURE_SOCKET[] = "/tmp/e2egl-osd.socket";
static const char E2EGL_CAPTURE_MAGIC[8] = {'E', '2', 'E', 'G', 'L', '0', '1', 0};
static const uint32_t E2EGL_CAPTURE_FORMAT_BGRA = 1;

struct E2EGLCaptureHeader {
	char magic[8];
	uint32_t width;
	uint32_t height;
	uint32_t stride;
	uint32_t format;
};

static bool e2eglWriteAll(int fd, const void* data, size_t len) {
	const uint8_t* ptr = static_cast<const uint8_t*>(data);
	while (len) {
#ifdef MSG_NOSIGNAL
		const ssize_t written = send(fd, ptr, len, MSG_NOSIGNAL);
#else
		const ssize_t written = send(fd, ptr, len, 0);
#endif
		if (written < 0) {
			if (errno == EINTR)
				continue;
			return false;
		}
		if (!written)
			return false;
		ptr += written;
		len -= written;
	}
	return true;
}

static int divFloorSigned(long long numerator, int denominator) {
	if (denominator <= 0)
		return 0;
	if (numerator >= 0)
		return (int)(numerator / denominator);
	return -(int)((-numerator + denominator - 1) / denominator);
}

static int divCeilSigned(long long numerator, int denominator) {
	if (denominator <= 0)
		return 0;
	if (numerator >= 0)
		return (int)((numerator + denominator - 1) / denominator);
	return -(int)((-numerator) / denominator);
}

static float colorComponent(unsigned char value) {
	return value / 255.0f;
}

static float colorAlpha(const gRGB& color) {
	return 1.0f - (color.a / 255.0f);
}

static void appendRectVertices(std::vector<float>& vertices, const eRect& area) {
	const float x = area.x();
	const float y = area.y();
	const float w = area.width();
	const float h = area.height();
	vertices.push_back(x);
	vertices.push_back(y);
	vertices.push_back(x);
	vertices.push_back(y + h);
	vertices.push_back(x + w);
	vertices.push_back(y);
	vertices.push_back(x + w);
	vertices.push_back(y);
	vertices.push_back(x);
	vertices.push_back(y + h);
	vertices.push_back(x + w);
	vertices.push_back(y + h);
}

static void appendColoredRectVertices(std::vector<float>& vertices, const eRect& area, const gRGB& color) {
	const float r = colorComponent(color.r);
	const float g = colorComponent(color.g);
	const float b = colorComponent(color.b);
	const float a = colorAlpha(color);
	const float x = area.x();
	const float y = area.y();
	const float w = area.width();
	const float h = area.height();
	const float rect_vertices[12] = {x, y, x, y + h, x + w, y, x + w, y, x, y + h, x + w, y + h};

	for (unsigned int i = 0; i < 6; ++i) {
		vertices.push_back(rect_vertices[i * 2 + 0]);
		vertices.push_back(rect_vertices[i * 2 + 1]);
		vertices.push_back(r);
		vertices.push_back(g);
		vertices.push_back(b);
		vertices.push_back(a);
	}
}

static int s_egl_animation_current = 0;
static int s_egl_animation_speed = 15;
static bool s_egl_animation_profiles = true;
static int s_egl_animation_dialog = 18;
static int s_egl_animation_popup = 16;
static int s_egl_animation_toast = 17;
static int s_egl_animation_toast_speed = 10;
static bool s_egl_animation_listbox = false;
// Read by the render thread when an animation starts.
static std::atomic<bool> s_egl_animation_event{false};
static std::atomic<bool> s_egl_animation_vsync{false};
static const int E2EGL_WINDOW_ANIMATION_MAX = gWindowAnimationPresetCount - 1;

static int clampInt(int value, int min_value, int max_value) {
	return std::max(min_value, std::min(max_value, value));
}

static float clampFloat(float value, float min_value, float max_value) {
	return std::max(min_value, std::min(max_value, value));
}

static bool isToastLikeWindow(const eRect& source, int screen_width, int screen_height) {
	if (source.empty())
		return false;

	const float screen_w = std::max(1.0f, (float)screen_width);
	const float screen_h = std::max(1.0f, (float)screen_height);
	const float width_ratio = (float)source.width() / screen_w;
	const float height_ratio = (float)source.height() / screen_h;
	return width_ratio > 0.08f && width_ratio < 0.94f && height_ratio < 0.28f
		&& (source.top() < (int)(screen_h * 0.24f) || source.bottom() > (int)(screen_h * 0.72f));
}

static int effectiveWindowAnimationForRect(const eRect& source, int screen_width, int screen_height) {
	const int base_animation = s_egl_animation_current;
	if (!s_egl_animation_profiles || (base_animation != 15 && base_animation != 16) || source.empty())
		return base_animation;

	const float screen_w = std::max(1.0f, (float)screen_width);
	const float screen_h = std::max(1.0f, (float)screen_height);
	const float width_ratio = (float)source.width() / screen_w;
	const float height_ratio = (float)source.height() / screen_h;
	const bool small_dialog = width_ratio < 0.68f && height_ratio < 0.68f;
	const bool toast_like = isToastLikeWindow(source, screen_width, screen_height);
	const bool side_panel = height_ratio > 0.42f && width_ratio < 0.76f
		&& (source.left() < (int)(screen_w * 0.12f) || source.right() > (int)(screen_w * 0.88f));
	const bool popup_panel = !toast_like && !small_dialog && width_ratio < 0.82f && height_ratio < 0.74f;

	if (toast_like)
		return s_egl_animation_toast;
	if (small_dialog && s_egl_animation_dialog > 0)
		return s_egl_animation_dialog;
	if ((side_panel || popup_panel) && s_egl_animation_popup > 0)
		return s_egl_animation_popup;
	return base_animation;
}

static int windowAnimationDurationMs(const eRect& source, int screen_width, int screen_height) {
	const bool toast_like = isToastLikeWindow(source, screen_width, screen_height);
	const int speed = toast_like ? s_egl_animation_toast_speed : s_egl_animation_speed;
#ifdef DREAMNEXTGEN
	const int duration_factor = 12;
#else
	const int duration_factor = 6;
#endif
	return toast_like ? clampInt(speed * duration_factor, 60, 240) : clampInt(speed * duration_factor, 80, 420);
}

static bool opcodeDrawsToSurface(gOpcode::Opcode opcode) {
	switch (opcode) {
	case gOpcode::renderText:
	case gOpcode::renderPara:
	case gOpcode::fill:
	case gOpcode::fillRegion:
	case gOpcode::clear:
	case gOpcode::blit:
	case gOpcode::blitTransition:
	case gOpcode::gradient:
	case gOpcode::rectangle:
	case gOpcode::line:
	case gOpcode::enableSpinner:
	case gOpcode::disableSpinner:
	case gOpcode::incrementSpinner:
		return true;
	default:
		return false;
	}
}

static bool opcodeCanKeepPendingText(gOpcode::Opcode opcode) {
	switch (opcode) {
	case gOpcode::renderText:
	case gOpcode::renderPara:
	case gOpcode::setFont:
	case gOpcode::setBackgroundColor:
	case gOpcode::setForegroundColor:
	case gOpcode::setBackgroundColorRGB:
	case gOpcode::setForegroundColorRGB:
	case gOpcode::setGradient:
	case gOpcode::setRadius:
	case gOpcode::setBorder:
	case gOpcode::setOffset:
	case gOpcode::setClip:
	case gOpcode::addClip:
	case gOpcode::popClip:
		return true;
	default:
		return false;
	}
}

static bool opcodeCanRunWithoutEGLContext(gOpcode::Opcode opcode) {
	switch (opcode) {
	case gOpcode::setFont:
	case gOpcode::setBackgroundColor:
	case gOpcode::setForegroundColor:
	case gOpcode::setBackgroundColorRGB:
	case gOpcode::setForegroundColorRGB:
	case gOpcode::setGradient:
	case gOpcode::setRadius:
	case gOpcode::setBorder:
	case gOpcode::setOffset:
	case gOpcode::setClip:
	case gOpcode::addClip:
	case gOpcode::popClip:
		return true;
	default:
		return false;
	}
}

static bool regionCoversRect(const gRegion& region, const eRect& bounds) {
	if (region.extends != bounds)
		return false;

	long long covered = 0;
	for (unsigned int i = 0; i < region.rects.size(); ++i) {
		eRect rect = region.rects[i] & bounds;
		if (!rect.empty())
			covered += (long long)rect.width() * rect.height();
	}
	return covered >= (long long)bounds.width() * bounds.height();
}

static void logEGLConfig(EGLDisplay display, EGLConfig config, int version) {
	EGLint red = 0, green = 0, blue = 0, alpha = 0;
	EGLint depth = 0, stencil = 0, surface = 0, native_visual = 0;
	EGLint sample_buffers = 0, samples = 0;

	eglGetConfigAttrib(display, config, EGL_RED_SIZE, &red);
	eglGetConfigAttrib(display, config, EGL_GREEN_SIZE, &green);
	eglGetConfigAttrib(display, config, EGL_BLUE_SIZE, &blue);
	eglGetConfigAttrib(display, config, EGL_ALPHA_SIZE, &alpha);
	eglGetConfigAttrib(display, config, EGL_DEPTH_SIZE, &depth);
	eglGetConfigAttrib(display, config, EGL_STENCIL_SIZE, &stencil);
	eglGetConfigAttrib(display, config, EGL_SURFACE_TYPE, &surface);
	eglGetConfigAttrib(display, config, EGL_NATIVE_VISUAL_ID, &native_visual);
	eglGetConfigAttrib(display, config, EGL_SAMPLE_BUFFERS, &sample_buffers);
	eglGetConfigAttrib(display, config, EGL_SAMPLES, &samples);

	eDebug("[gEGLDC] EGL config GLES%d rgba=%d/%d/%d/%d depth=%d stencil=%d surface=0x%x native=0x%x samples=%d/%d",
		version, red, green, blue, alpha, depth, stencil, surface, native_visual, sample_buffers, samples);
}

static bool textRectsCanMerge(const eRect& a, const eRect& b) {
	const int overlap_top = std::max(a.top(), b.top());
	const int overlap_bottom = std::min(a.bottom(), b.bottom());
	if (overlap_top >= overlap_bottom)
		return false;

	const int min_height = std::max(1, std::min(a.height(), b.height()));
	if ((overlap_bottom - overlap_top) * 2 < min_height)
		return false;

	int gap = 0;
	if (a.right() < b.left())
		gap = b.left() - a.right();
	else if (b.right() < a.left())
		gap = a.left() - b.right();

	return gap <= 32;
}

static unsigned long long e2eglNowUs() {
	return gAnimationNowUs();
}

// Animation progress follows the elapsed time, so the duration does not depend on the output frame rate.
static float animationProgress(unsigned long long start_us, int duration_ms) {
	gAnimationClock clock;
	clock.start(start_us, duration_ms, gAnimationEasingLinear);
	return clock.sample(gAnimationNowUs()).t;
}

// Keeps animation frames at least 16 ms apart where presenting does not wait for the display.
static void waitForNextAnimationFrame(unsigned long long frame_start_us) {
	const unsigned long long next_us = frame_start_us + 16000ULL;
	const unsigned long long now_us = e2eglNowUs();
	if (next_us > now_us)
		usleep((useconds_t)(next_us - now_us));
}

class e2eglScopedTimer {
public:
	e2eglScopedTimer(unsigned long long& target) : m_target(target), m_start_us(e2eglNowUs()) {}
	~e2eglScopedTimer() { m_target += e2eglNowUs() - m_start_us; }

private:
	unsigned long long& m_target;
	unsigned long long m_start_us;
};

// A synchronous animation samples the captured frame as its old content;
// holding the capture keeps per-frame output from replacing it.
struct FrameCaptureHold {
	explicit FrameCaptureHold(bool& flag) : held(flag) { held = true; }
	~FrameCaptureHold() { held = false; }
	bool& held;
};

bool e2eglTraceGlEnabled() {
	static int enabled = -1;
	if (enabled < 0) {
		const char* env = getenv("E2EGL_TRACE_GL");
		enabled = (env && *env && strcmp(env, "0")) ? 1 : 0;
	}
	return enabled != 0;
}

static unsigned int e2eglTraceGlLimit() {
	static int limit = -1;
	if (limit < 0) {
		const char* env = getenv("E2EGL_TRACE_GL_LIMIT");
		limit = env && *env ? atoi(env) : 240;
	}
	return limit < 0 ? 0 : (unsigned int)limit;
}

static unsigned long long e2eglTraceGlSlowUs() {
	static long long slow_us = -1;
	if (slow_us < 0) {
		const char* env = getenv("E2EGL_TRACE_GL_SLOW_US");
		slow_us = env && *env ? atoll(env) : 0;
	}
	return slow_us < 0 ? 0 : (unsigned long long)slow_us;
}

static bool e2eglTraceOpsEnabled() {
	static int enabled = -1;
	if (enabled < 0) {
		const char* env = getenv("E2EGL_TRACE_OPS");
		enabled = (env && *env && strcmp(env, "0")) ? 1 : 0;
	}
	return enabled != 0;
}

static bool e2eglAnimationDamageEnabled() {
	static int enabled = -1;
	if (enabled < 0) {
		const char* env = getenv("E2EGL_ANIMATION_DAMAGE");
		enabled = (!env || !*env || strcmp(env, "0")) ? 1 : 0;
	}
	return enabled != 0;
}

static unsigned long long rectPixels(const eRect& rect) {
	return rect.empty() ? 0 : (unsigned long long)rect.width() * (unsigned long long)rect.height();
}

static void logColorOp(const char* op, const eRect& area, const gRGB& color, bool blend) {
	if (!e2eglTraceOpsEnabled())
		return;

	eDebug("[e2egl:op] %s area=%d,%d %dx%d color=#%02x%02x%02x inva=%u alpha=%.3f blend=%d",
		op, area.x(), area.y(), area.width(), area.height(), color.r, color.g, color.b, color.a, colorAlpha(color), blend ? 1 : 0);
}

static void logBlitOp(const char* op, const eRect& dest, const eRect& src, gPixmap* pixmap, int flags) {
	if (!e2eglTraceOpsEnabled())
		return;

	gUnmanagedSurface* surface = pixmap ? pixmap->surface : nullptr;
	eDebug("[e2egl:op] %s dst=%d,%d %dx%d src=%d,%d %dx%d pix=%dx%dx%d tex=%u flags=0x%x transparent=%d",
		op, dest.x(), dest.y(), dest.width(), dest.height(), src.x(), src.y(), src.width(), src.height(),
		surface ? surface->x : 0, surface ? surface->y : 0, surface ? surface->bpp : 0, surface ? surface->gl_texture_id : 0,
		flags, surface && surface->transparent ? 1 : 0);
}

void gEGLDCSetAnimationCurrent(int animation) {
	s_egl_animation_current = clampInt(animation, 0, E2EGL_WINDOW_ANIMATION_MAX);
	eDebug("[gEGLDC] window animation set to %d", s_egl_animation_current);
}

void gEGLDCSetAnimationSpeed(int speed) {
	s_egl_animation_speed = clampInt(speed, 1, 100);
	gSelectionAnimation::setSpeed(s_egl_animation_speed);
	eDebug("[gEGLDC] window animation speed set to %d", s_egl_animation_speed);
}

void gEGLDCSetToastAnimationSpeed(int speed) {
	s_egl_animation_toast_speed = clampInt(speed, 1, 100);
	eDebug("[gEGLDC] toast animation speed set to %d", s_egl_animation_toast_speed);
}

void gEGLDCSetAnimationListbox(int animation) {
	s_egl_animation_listbox = animation != 0;
	eDebug("[gEGLDC] smooth list selection %s", s_egl_animation_listbox ? "enabled" : "disabled");
}

void gEGLDCSetAnimationEvent(int enabled, int vsync) {
	s_egl_animation_event = enabled != 0;
	s_egl_animation_vsync = enabled && vsync;
	eDebug("[gEGLDC] event based animations %s, vsync pacing %s", enabled ? "enabled" : "disabled", enabled && vsync ? "enabled" : "disabled");
}

bool gEGLDC::supportsListboxAnimations() const {
	return s_egl_animation_listbox;
}

void gEGLDCSetAnimationProfiles(int enabled, int dialog, int popup, int toast) {
	s_egl_animation_profiles = enabled != 0;
	s_egl_animation_dialog = clampInt(dialog, 0, E2EGL_WINDOW_ANIMATION_MAX);
	s_egl_animation_popup = clampInt(popup, 0, E2EGL_WINDOW_ANIMATION_MAX);
	s_egl_animation_toast = clampInt(toast, 0, E2EGL_WINDOW_ANIMATION_MAX);
	eDebug("[gEGLDC] window animation profiles %s: dialog=%d popup=%d toast=%d",
		s_egl_animation_profiles ? "enabled" : "disabled",
		s_egl_animation_dialog, s_egl_animation_popup, s_egl_animation_toast);
}

static glyph_key_t hashGlyphMask(gPixmap* glyph_mask) {
	const gUnmanagedSurface* surface = glyph_mask ? glyph_mask->surface : nullptr;
	if (!surface || !surface->data)
		return 0;

	const int width = surface->x;
	const int height = surface->y;
	int pitch = surface->stride ? surface->stride : width;

	uint64_t hash = 1469598103934665603ULL;
	auto mix = [&hash](uint64_t value) {
		for (int i = 0; i < 8; ++i) {
			hash ^= (value >> (i * 8)) & 0xff;
			hash *= 1099511628211ULL;
		}
	};

	mix((uint64_t)width);
	mix((uint64_t)height);
	mix((uint64_t)(uint32_t)pitch);

	const uint8_t* data = (const uint8_t*)surface->data;
	for (int row = 0; row < height; ++row) {
		const uint8_t* src_row = pitch > 0 ? data + (row * pitch) : data + ((height - 1 - row) * -pitch);
		for (int x = 0; x < width; ++x) {
			hash ^= src_row[x];
			hash *= 1099511628211ULL;
		}
	}

	// Bit 63 marks keys from glyph identity (glyphAtlasKey in font.cpp).
	return hash & ~(1ULL << 63);
}

// Initialization is now managed by gEGLDCAutoInit in egl_init.cpp
// to support runtime fallback to FBDC/SDLDC.

// ---------------------------------------------------------------------------
// tryInitEGL – attempts to create an EGL context for a specific GLES version.
// Returns true on success.  On failure the EGL state is left clean so that the
// caller can immediately try again with a different version.
// ---------------------------------------------------------------------------
bool gEGLDC::tryInitEGL(int version) {
	if (!m_window_provider || !m_native_window_ready) {
		eDebug("[gEGLDC] no usable native window provider for GLES%d.", version);
		return false;
	}

	// 1. get the native display from our platform provider
	EGLNativeDisplayType native_display = m_window_provider->getNativeDisplay();

	m_egl_display = eglGetDisplay(native_display);
	if (m_egl_display == EGL_NO_DISPLAY) {
		eDebug("[gEGLDC] error: eglGetDisplay failed.");
		return false;
	}

	// 2. initialize EGL (only on first call; harmless to call again)
	EGLint major, minor;
	if (!eglInitialize(m_egl_display, &major, &minor)) {
		eDebug("[gEGLDC] error: eglInitialize failed.");
		return false;
	}
	m_egl_major = major;
	m_egl_minor = minor;
	eDebug("[gEGLDC] EGL version %d.%d initialised", major, minor);

#ifdef HAVE_DREAMBCM_EGL
	if (auto *provider = dynamic_cast<DreamBcmWindowProvider*>(m_window_provider)) {
		if (!provider->prepareEGL())
			return false;
	}
#endif

	// 3. choose EGL config for the requested GLES version
	EGLint renderable_type = (version >= 3) ? EGL_OPENGL_ES3_BIT_KHR : EGL_OPENGL_ES2_BIT;

#ifdef DREAMNEXTGEN
	// The GPU draws into the framebuffer pages, the context only needs a placeholder surface.
	const EGLint config_attribs[] = {
		EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, renderable_type, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 0, EGL_STENCIL_SIZE, 0,
		EGL_NONE};

	EGLint num_configs = 0;
	m_preserved_swap = false;
	if (!eglChooseConfig(m_egl_display, config_attribs, &m_egl_config, 1, &num_configs) || num_configs == 0) {
		eDebug("[gEGLDC] no suitable EGL config found for GLES%d.", version);
		return false;
	}
#else
	const EGLint preserved_config_attribs[] = {
		EGL_SURFACE_TYPE, EGL_WINDOW_BIT | EGL_SWAP_BEHAVIOR_PRESERVED_BIT, EGL_RENDERABLE_TYPE, renderable_type, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
		EGL_DEPTH_SIZE, 0, EGL_STENCIL_SIZE, 0, EGL_NONE};
	const EGLint config_attribs[] = {
		EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, renderable_type, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 0, EGL_STENCIL_SIZE, 0,
		EGL_NONE};

	EGLint num_configs = 0;
	m_preserved_swap = false;
	if (!e2eglForceDestroyedSwap() && eglChooseConfig(m_egl_display, preserved_config_attribs, &m_egl_config, 1, &num_configs) && num_configs > 0) {
		m_preserved_swap = true;
	} else if (!eglChooseConfig(m_egl_display, config_attribs, &m_egl_config, 1, &num_configs) || num_configs == 0) {
		eDebug("[gEGLDC] no suitable EGL config found for GLES%d.", version);
		return false;
	}
#endif
	logEGLConfig(m_egl_display, m_egl_config, version);

	// 4. create the context
	const EGLint context_attribs[] = {EGL_CONTEXT_CLIENT_VERSION, version, EGL_NONE};

	m_bound_framebuffer = 0;
	m_scene_viewport_set = false;
	m_egl_context = eglCreateContext(m_egl_display, m_egl_config, EGL_NO_CONTEXT, context_attribs);
	if (m_egl_context == EGL_NO_CONTEXT) {
		eDebug("[gEGLDC] eglCreateContext for GLES%d failed.", version);
		return false;
	}

#ifdef DREAMNEXTGEN
	// 5. bind the context to the framebuffer pages
	if (!createFramebufferOutput()) {
		eglDestroyContext(m_egl_display, m_egl_context);
		m_egl_context = EGL_NO_CONTEXT;
		return false;
	}
#else
	// 5. create the window surface
	EGLNativeWindowType native_window = m_window_provider->getNativeWindow();
	if (!native_window && e2eglRequiresNativeWindow()) {
		eDebug("[gEGLDC] native window is not available for GLES%d.", version);
		eglDestroyContext(m_egl_display, m_egl_context);
		m_egl_context = EGL_NO_CONTEXT;
		return false;
	}
	m_egl_surface = eglCreateWindowSurface(m_egl_display, m_egl_config, native_window, nullptr);
	if (m_egl_surface == EGL_NO_SURFACE) {
		eDebug("[gEGLDC] eglCreateWindowSurface failed. EGL error: 0x%x", eglGetError());
		eglDestroyContext(m_egl_display, m_egl_context);
		m_egl_context = EGL_NO_CONTEXT;
		return false;
	}
	applySwapBehavior();

	// 6. make context current
	if (!eglMakeCurrent(m_egl_display, m_egl_surface, m_egl_surface, m_egl_context)) {
		eDebug("[gEGLDC] eglMakeCurrent failed.");
		eglDestroySurface(m_egl_display, m_egl_surface);
		eglDestroyContext(m_egl_display, m_egl_context);
		m_egl_surface = EGL_NO_SURFACE;
		m_egl_context = EGL_NO_CONTEXT;
		return false;
	}
#endif

	m_gles_version = version;
	return true;
}

#ifdef DREAMNEXTGEN
#ifndef HAVE_GLES3
#error "DreamNextGen framebuffer output needs GLES3 (glBlitFramebuffer)"
#endif
bool gEGLDC::createFramebufferOutput() {
	if (m_egl_surface == EGL_NO_SURFACE) {
		const EGLint pbuffer_attribs[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
		m_egl_surface = eglCreatePbufferSurface(m_egl_display, m_egl_config, pbuffer_attribs);
		if (m_egl_surface == EGL_NO_SURFACE) {
			eDebug("[gEGLDC] eglCreatePbufferSurface failed. EGL error: 0x%x", eglGetError());
			return false;
		}
	}
	if (eglGetCurrentContext() != m_egl_context || eglGetCurrentSurface(EGL_DRAW) != m_egl_surface) {
		if (!eglMakeCurrent(m_egl_display, m_egl_surface, m_egl_surface, m_egl_context)) {
			eDebug("[gEGLDC] eglMakeCurrent failed. EGL error: 0x%x", eglGetError());
			eglDestroySurface(m_egl_display, m_egl_surface);
			m_egl_surface = EGL_NO_SURFACE;
			return false;
		}
	}
	const bool created = m_fb_output.create(m_egl_display, surfaceWidth(), surfaceHeight());
	// Recreating the output can delete the currently bound scanout page.
	GLint framebuffer = 0;
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
	m_bound_framebuffer = framebuffer;
	if (!created) {
		// Without a surface exec() keeps retrying through refresh().
		unbindContext();
		eglDestroySurface(m_egl_display, m_egl_surface);
		m_egl_surface = EGL_NO_SURFACE;
		return false;
	}
	return true;
}
#endif

bool gEGLDC::makeCurrent(bool* alreadyCurrent) {
	if (!isInitialized() || m_egl_display == EGL_NO_DISPLAY || m_egl_surface == EGL_NO_SURFACE)
		return false;

	const bool current = eglGetCurrentContext() == m_egl_context;
	if (alreadyCurrent)
		*alreadyCurrent = current;
	if (!current && !eglMakeCurrent(m_egl_display, m_egl_surface, m_egl_surface, m_egl_context)) {
		eDebug("[gEGLDC] eglMakeCurrent failed. EGL error: 0x%x", eglGetError());
		return false;
	}

	// Before any draw or capture can reuse the slots.
	if (m_discard_compact)
		deleteCompactTextures();
	if (m_deferred_restore.texture) {
		const auto restore = m_deferred_restore;
		m_deferred_restore = {};
		if (m_preserved_swap && frameTextureSlot(restore.texture))
			restoreSelectionDamage(restore);
	}
	return true;
}

bool gEGLDC::releaseCurrent() {
	// The render thread keeps the context for good, only other threads hand it back.
	if (onRenderThread())
		return false;
	if (m_egl_display != EGL_NO_DISPLAY && eglGetCurrentContext() == m_egl_context) {
		eglMakeCurrent(m_egl_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
		return true;
	}
	return false;
}

void gEGLDC::unbindContext() {
	// EGL keeps a surface alive while it is current, so unbind before destroying it.
	if (m_egl_display != EGL_NO_DISPLAY && eglGetCurrentContext() == m_egl_context)
		eglMakeCurrent(m_egl_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
}

bool gEGLDC::onRenderThread() const {
	return m_render_thread_known && pthread_equal(pthread_self(), m_render_thread);
}

bool gEGLDC::runOnRenderThread(const std::function<void()>& function) {
	static thread_local bool direct_call = false;
	if (direct_call || onRenderThread())
		return false;

	gRC* rc = gRC::getInstance();
	{
		std::lock_guard<std::recursive_mutex> egl_lock(m_egl_mutex);
		if (!rc || !m_render_thread_known) {
			// No render thread yet (or no more): run here, the lock keeps it from binding the context meanwhile.
			direct_call = true;
			function();
			direct_call = false;
			return true;
		}
	}

	rc->invoke(function, this);
	return true;
}

void gEGLDC::applySwapBehavior() {
	if (m_egl_display == EGL_NO_DISPLAY || m_egl_surface == EGL_NO_SURFACE)
		return;

	if (e2eglForceDestroyedSwap()) {
		m_preserved_swap = false;
		if (!eglSurfaceAttrib(m_egl_display, m_egl_surface, EGL_SWAP_BEHAVIOR, EGL_BUFFER_DESTROYED))
			eDebug("[gEGLDC] EGL destroyed swap request failed for Broadcom EGL. EGL error: 0x%x", eglGetError());
		eDebug("[gEGLDC] EGL swap behavior: destroyed (Broadcom preserved swap ignored)");
		return;
	}

	if (!eglSurfaceAttrib(m_egl_display, m_egl_surface, EGL_SWAP_BEHAVIOR, EGL_BUFFER_PRESERVED)) {
		m_preserved_swap = false;
		eDebug("[gEGLDC] EGL preserved swap unavailable. EGL error: 0x%x", eglGetError());
		return;
	}

	EGLint behavior = EGL_BUFFER_DESTROYED;
	eglQuerySurface(m_egl_display, m_egl_surface, EGL_SWAP_BEHAVIOR, &behavior);
	m_preserved_swap = behavior == EGL_BUFFER_PRESERVED;
	eDebug("[gEGLDC] EGL swap behavior: %s", m_preserved_swap ? "preserved" : "destroyed");
}

bool gEGLDC::runSurfaceOperation(const std::function<bool(gTextureManager&)>& operation)
{
#if (defined(DREAMNEXTGEN) || (defined(DREAMBCM_ION_ACCEL) && defined(HAVE_DREAMBCM_EGL))) && defined(HAVE_GLES3)
	bool result = false;
	if (runOnRenderThread([&]() { result = runSurfaceOperation(operation); }))
		return result;
	std::lock_guard<std::recursive_mutex> lock(m_egl_mutex);
	endTextureTarget();
	if (m_graphics_suspended || !isInitialized() || !makeCurrent() || !gles::isGLES3())
		return false;
	flushFillBatch();
	flushTextBatch();
	m_texture_manager.processDeletions();
	GLint readFbo, drawFbo, viewport[4], scissor[4], program, buffer, vao, activeTexture, texture, pack, unpack;
	GLboolean mask[4];
	const GLenum capabilities[] = {GL_BLEND, GL_SCISSOR_TEST, GL_DEPTH_TEST, GL_STENCIL_TEST, GL_CULL_FACE, GL_DITHER, GL_RASTERIZER_DISCARD};
	GLboolean enabled[sizeof(capabilities) / sizeof(capabilities[0])];
	glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);
	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
	glGetIntegerv(GL_VIEWPORT, viewport);
	glGetIntegerv(GL_SCISSOR_BOX, scissor);
	glGetIntegerv(GL_CURRENT_PROGRAM, &program);
	glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &buffer);
	glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
	glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
	glGetIntegerv(GL_PACK_ALIGNMENT, &pack);
	glGetIntegerv(GL_UNPACK_ALIGNMENT, &unpack);
	glGetBooleanv(GL_COLOR_WRITEMASK, mask);
	glActiveTexture(GL_TEXTURE0);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
	for (size_t i = 0; i < sizeof(capabilities) / sizeof(capabilities[0]); ++i) {
		enabled[i] = glIsEnabled(capabilities[i]);
		glDisable(capabilities[i]);
	}
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	gles::takeErrors("before surface operation");
	GLuint operationVao = 0;
	glGenVertexArrays(1, &operationVao);
	glBindVertexArray(operationVao);
	if (gles::takeErrors("surface operation setup") == GL_NO_ERROR)
		result = operation(m_texture_manager);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, readFbo);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, drawFbo);
	m_bound_framebuffer = drawFbo;
	glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
	glScissor(scissor[0], scissor[1], scissor[2], scissor[3]);
	glColorMask(mask[0], mask[1], mask[2], mask[3]);
	for (size_t i = 0; i < sizeof(capabilities) / sizeof(capabilities[0]); ++i)
		if (enabled[i]) glEnable(capabilities[i]); else glDisable(capabilities[i]);
	glBindVertexArray(vao);
	glDeleteVertexArrays(1, &operationVao);
	glBindBuffer(GL_ARRAY_BUFFER, buffer);
	glUseProgram(program);
	glBindTexture(GL_TEXTURE_2D, texture);
	glActiveTexture(activeTexture);
	glPixelStorei(GL_PACK_ALIGNMENT, pack);
	glPixelStorei(GL_UNPACK_ALIGNMENT, unpack);
	return result;
#else
	(void)operation;
	return false;
#endif
}

void gEGLDC::primeEGLSurface(bool preserve_scene) {
#if !defined(HAVE_DREAMBCM_EGL) && !defined(DREAMNEXTGEN)
	(void)preserve_scene;
#endif
#if defined(HAVE_VUPLUS_EGL) || defined(HAVE_VUPLUS_MIPSEL_EGL) || defined(HAVE_NXPL_EGL) || defined(HAVE_V3DPLATFORM_EGL) || defined(HAVE_AMLOGIC_FBDEV) || defined(HAVE_HISILICON_EGL) || defined(HAVE_DREAMBCM_EGL) || defined(HAVE_LIBSDL) || defined(DREAMNEXTGEN)
	if (m_egl_display == EGL_NO_DISPLAY || m_egl_surface == EGL_NO_SURFACE || m_egl_context == EGL_NO_CONTEXT)
		return;
#if defined(HAVE_DREAMBCM_EGL) || defined(DREAMNEXTGEN)
	const bool scene_preserved = preserve_scene && sceneFramebufferActive() && m_scene_frame_valid;
#else
	const bool scene_preserved = false;
#endif

	bindWindowFramebuffer();
	glDisable(GL_BLEND);
	glDisable(GL_SCISSOR_TEST);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glViewport(0, 0, surfaceWidth(), surfaceHeight());
	glClearColor(0.0f, 0.0f, 0.0f, 0.0f);

#if defined(HAVE_V3DPLATFORM_EGL)
	const int swap_count = 3;
#elif defined(HAVE_VUPLUS_EGL)
	const int swap_count = 5;
#elif defined(HAVE_NXPL_EGL)
	const int swap_count = e2eglNxplUseVideoModeSurface() ? 5 : (m_preserved_swap ? 1 : 3);
#elif !defined(DREAMNEXTGEN)
	const int swap_count = m_preserved_swap ? 1 : 3;
#endif
#ifdef DREAMNEXTGEN
	// The pages are drawn directly, so no stale OSD content can become visible after clearing them.
	m_fb_output.clearPages();
	const int cleared_swaps = m_fb_output.pages();
#else
	int cleared_swaps = 0;
	for (int i = 0; i < swap_count; ++i) {
		glClear(GL_COLOR_BUFFER_BIT);
		if (!eglSwapBuffers(m_egl_display, m_egl_surface)) {
			eDebug("[gEGLDC] EGL surface prime swap failed. EGL error: 0x%x", eglGetError());
			break;
		}
		++cleared_swaps;
	}
#endif

	glClear(GL_COLOR_BUFFER_BIT);
	glFlush();
	m_last_frame_valid = false;
	m_frame_restore_pending = false;
	invalidateSpinnerBackground(true);
	if (sceneFramebufferWanted() && ensureSceneFramebuffer() && !scene_preserved)
		clearSceneFramebuffer();
	bindWindowFramebuffer();
#ifdef HAVE_DREAMBCM_EGL
	eDebug("[gEGLDC] primed EGL surface %dx%d logical=%dx%d with %d clear swap(s), preserved=%d scene_preserved=%d",
		surfaceWidth(), surfaceHeight(), m_width, m_height, cleared_swaps, m_preserved_swap ? 1 : 0, scene_preserved ? 1 : 0);
#else
	eDebug("[gEGLDC] primed EGL surface %dx%d logical=%dx%d with %d clear swap(s), preserved=%d",
		surfaceWidth(), surfaceHeight(), m_width, m_height, cleared_swaps, m_preserved_swap ? 1 : 0);
#endif
#endif
}

// ---------------------------------------------------------------------------
// initEGL – cascades from GLES3 down to GLES2, then initialises shaders.
// ---------------------------------------------------------------------------
bool gEGLDC::initEGL() {
	if (!m_window_provider || !m_native_window_ready) {
		eDebug("[gEGLDC] native window provider unavailable, falling back.");
		return false;
	}

	auto tryGLESVersions = [this]() {
		if (tryInitEGL(3))
			return true;
		eDebug("[gEGLDC] GLES3 not available, falling back to GLES2.");
		return tryInitEGL(2);
	};

	bool egl_ready = tryGLESVersions();

#ifdef HAVE_VUPLUS_EGL
	if (!egl_ready && m_video_mode_surface_active) {
		const int failed_width = surfaceWidth();
		const int failed_height = surfaceHeight();
		struct SurfaceSize {
			int width;
			int height;
		};
		const SurfaceSize fallback_sizes[] = {
			{1280, 720}
		};

		m_video_mode_surface_active = false;
		for (const SurfaceSize& fallback : fallback_sizes) {
			if (fallback.width > failed_width || fallback.height > failed_height ||
				(fallback.width == failed_width && fallback.height == failed_height))
				continue;

			if (m_egl_display != EGL_NO_DISPLAY) {
				eglTerminate(m_egl_display);
				m_egl_display = EGL_NO_DISPLAY;
			}
			m_surface_width = fallback.width;
			m_surface_height = fallback.height;
			eDebug("[gEGLDC] Vu+ native window rejected %dx%d, retrying driver-safe surface %dx%d logical=%dx%d",
				failed_width, failed_height, fallback.width, fallback.height, m_width, m_height);
			m_native_window_ready = m_window_provider->init(fallback.width, fallback.height);
			if (!m_native_window_ready) {
				eDebug("[gEGLDC] Vu+ native window fallback init failed for %dx%d",
					fallback.width, fallback.height);
				continue;
			}
			if (tryGLESVersions()) {
				egl_ready = true;
				eDebug("[gEGLDC] Vu+ driver-safe EGL surface selected: %dx%d logical=%dx%d",
					fallback.width, fallback.height, m_width, m_height);
				break;
			}
		}
	}
#endif

	if (!egl_ready) {
		eDebug("[gEGLDC] error: neither GLES3 nor GLES2 could be initialised.");
		return false;
	}

	// Publish the detected version so all shaders can query it
	gles::version = m_gles_version;
	eDebug("[gEGLDC] GLES%d context created.", m_gles_version);

	m_texture_manager.setDisplay(m_egl_display);

	// 7. basic GL state
	applyWindowViewport();
	eglSwapInterval(m_egl_display, 1);
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &m_max_texture_size);
	eDebug("[gEGLDC] GL maximum texture size: %d", m_max_texture_size);

	const char* egl_extensions = eglQueryString(m_egl_display, EGL_EXTENSIONS);
	const char* gl_extensions = (const char*)glGetString(GL_EXTENSIONS);
#if defined(DREAMNEXTGEN) || defined(HAVE_VUPLUS_EGL) || defined(HAVE_VUPLUS_MIPSEL_EGL) || defined(HAVE_NXPL_EGL) || defined(HAVE_V3DPLATFORM_EGL) || defined(HAVE_AMLOGIC_FBDEV) || defined(HAVE_HISILICON_EGL) || defined(HAVE_DREAMBCM_EGL)
	const bool bgra_upload = false;
#else
	const bool bgra_upload = hasExtension(gl_extensions, "GL_EXT_texture_format_BGRA8888");
#endif
	eDebug("[gEGLDC] dmabuf import: %s, EGL image target: %s, BGRA upload: %s", hasExtension(egl_extensions, "EGL_EXT_image_dma_buf_import") ? "yes" : "no",
		   hasExtension(gl_extensions, "GL_OES_EGL_image") ? "yes" : "no", bgra_upload ? "yes" : "no");

	// 8. initialise shaders and resources
	if (!m_basic_shader.init()) {
		eFatal("[gEGLDC] failed to initialise basic shader!");
		return false;
	}
	if (!m_advanced_shader.init()) {
		eFatal("[gEGLDC] failed to initialise advanced shader!");
		return false;
	}
	if (!m_texture_shader.init()) {
		eFatal("[gEGLDC] failed to initialise texture shader!");
		return false;
	}
	if (!m_text_shader.init()) {
		eFatal("[gEGLDC] failed to initialise text shader!");
		return false;
	}
	if (!m_font_atlas.init()) {
		eFatal("[gEGLDC] failed to initialise font atlas!");
		return false;
	}

	// 9. upload projection matrices
	m_basic_shader.setResolution((float)m_width, (float)m_height);
	m_advanced_shader.setResolution((float)m_width, (float)m_height);
	m_texture_shader.setResolution((float)m_width, (float)m_height);
	m_text_shader.setResolution((float)m_width, (float)m_height);
	primeEGLSurface();

	eDebug("[gEGLDC] GLES%d successfully initialised (%dx%d)", m_gles_version, m_width, m_height);
	releaseCurrent();
	startCaptureServer();
	return true;
}

int gEGLDC::surfaceWidth() const {
	return m_surface_width > 0 ? m_surface_width : m_width;
}

int gEGLDC::surfaceHeight() const {
	return m_surface_height > 0 ? m_surface_height : m_height;
}

bool gEGLDC::updateVideoModeSurfaceSize(const char* reason) {
#if defined(HAVE_VUPLUS_EGL)
	if (!m_video_mode_surface_active)
		return false;
#elif defined(HAVE_NXPL_EGL)
	if (!e2eglNxplUseVideoModeSurface())
		return false;
#else
	return false;
#endif

	const std::string mode = e2eglReadTextFile("/proc/stb/video/videomode");
	int width = 0;
	int height = 0;
	if (!e2eglVideoModeToSize(mode, width, height))
		return false;
	e2eglLimitVuplusNativeSurfaceSize(width, height);

	if (width == m_surface_width && height == m_surface_height)
		return false;

	eDebug("[gEGLDC] Broadcom video surface %s: mode='%s' %dx%d -> %dx%d logical=%dx%d",
		reason ? reason : "update", mode.c_str(), m_surface_width, m_surface_height, width, height, m_width, m_height);
	m_surface_width = width;
	m_surface_height = height;
	return true;
}

int gEGLDC::scaleSurfaceFloorX(int value) const {
	if (surfaceWidth() == m_width || m_width <= 0)
		return value;
	return divFloorSigned((long long)value * surfaceWidth(), m_width);
}

int gEGLDC::scaleSurfaceCeilX(int value) const {
	if (surfaceWidth() == m_width || m_width <= 0)
		return value;
	return divCeilSigned((long long)value * surfaceWidth(), m_width);
}

int gEGLDC::scaleSurfaceFloorY(int value) const {
	if (surfaceHeight() == m_height || m_height <= 0)
		return value;
	return divFloorSigned((long long)value * surfaceHeight(), m_height);
}

int gEGLDC::scaleSurfaceCeilY(int value) const {
	if (surfaceHeight() == m_height || m_height <= 0)
		return value;
	return divCeilSigned((long long)value * surfaceHeight(), m_height);
}

bool gEGLDC::currentFramebufferUsesSurface() const {
	if (!m_texture_target.isEmpty())
		return false;
	if (currentFramebufferIsScene())
		return sceneFramebufferUsesSurfaceScale();

	const bool osd_fullscreen = m_osd_left == 0 && m_osd_top == 0 && m_osd_width == m_width && m_osd_height == m_height;
	if (surfaceWidth() == m_width && surfaceHeight() == m_height && osd_fullscreen)
		return false;
	if (!sceneFramebufferActive())
		return true;

	return m_bound_framebuffer == 0;
}

void gEGLDC::setGlScissor(const eRect& rect) {
#ifdef GEGLDC_CHECK_STATE
	checkTrackedState();
#endif
	if (!m_texture_target.isEmpty()) {
		glScissor(rect.x(), rect.y(), rect.width(), rect.height()); // y-up texture projection
		return;
	}
	if (currentFramebufferIsScene()) {
		const eRect scene_rect = logicalToSceneRect(rect);
		glScissor(scene_rect.x(), m_scene_frame_height - scene_rect.bottom(), scene_rect.width(), scene_rect.height());
		return;
	}

	// Top-down pages are framebuffer objects, too, but cover the surface.
	if (!m_top_down && !currentFramebufferUsesSurface()) {
		int sx = rect.x();
		int sy = m_height - (rect.y() + rect.height());
		glScissor(sx, sy, rect.width(), rect.height());
		return;
	}

	const eRect surface_rect = logicalToSurfaceRect(rect);
	glScissor(surface_rect.x(), m_top_down ? surface_rect.y() : surfaceHeight() - surface_rect.bottom(), surface_rect.width(), surface_rect.height());
}

void gEGLDC::resetFrameStats(unsigned long long now_us) {
	if (!now_us)
		now_us = e2eglNowUs();
	const unsigned int next_frame = m_frame_stats_index + 1;
	m_frame_stats = FrameStats();
	m_frame_stats_index = next_frame;
	m_frame_stats.frame_start_us = now_us;
}

void gEGLDC::addTextureUploadStats() {
	gTextureUploadStats upload_stats;
	m_texture_manager.takeUploadStats(upload_stats);
	m_frame_stats.nativeImportFailures += upload_stats.importFailures;
	m_frame_stats.nativeWrites += upload_stats.nativeWrites;
	m_frame_stats.nativeSyncFailures += upload_stats.nativeSyncFailures;
	m_frame_stats.cpuUploadBytes += upload_stats.cpuUploadBytes;
	m_frame_stats.importedBytes += upload_stats.importedBytes;
	m_frame_stats.nativeWaitUs += upload_stats.nativeWaitUs;
	m_frame_stats.nativeSyncUs += upload_stats.nativeSyncUs;
	m_frame_stats.nativeBytes = std::max(m_frame_stats.nativeBytes, upload_stats.nativeBytes);
	m_frame_stats.texture_uploads += upload_stats.textures;
#ifdef ENABLE_GLES_TESTLAB
	m_frame_stats.ionUploads += upload_stats.ionUploads;
	m_frame_stats.ionAvoidedBytes += upload_stats.ionAvoidedBytes;
#endif
	m_frame_stats.texture_dmabuf_uploads += upload_stats.dmabuf;
	m_frame_stats.texture_32_direct_uploads += upload_stats.upload32_direct;
	m_frame_stats.texture16Uploads += upload_stats.upload16;
	m_frame_stats.texture_32_converted_uploads += upload_stats.upload32_converted;
	m_frame_stats.texture_8_clut_uploads += upload_stats.upload8_clut;
	m_frame_stats.texture_8_luma_uploads += upload_stats.upload8_luma;
	m_frame_stats.texture_content_cache_hits += upload_stats.content_cache_hits;
	m_frame_stats.texture_content_cache_misses += upload_stats.content_cache_misses;
	m_frame_stats.texture_upload_pixels += upload_stats.pixels;
	m_frame_stats.texture_upload_bytes += upload_stats.bytes;
}

void gEGLDC::logAndResetFrameStats() {
	const unsigned long long now_us = e2eglNowUs();
	addTextureUploadStats();

	const unsigned long long frame_us = m_frame_stats.frame_start_us ? now_us - m_frame_stats.frame_start_us : 0;
	const unsigned long long measured_draw_us =
		m_frame_stats.fill_us + m_frame_stats.rect_us + m_frame_stats.clear_us + m_frame_stats.line_us + m_frame_stats.blit_us + m_frame_stats.text_build_us + m_frame_stats.text_us +
		m_frame_stats.state_us + m_frame_stats.overlap_us + m_frame_stats.texture_gc_us + m_frame_stats.capture_us + m_frame_stats.restore_us + m_frame_stats.copy_us;
	const unsigned long long other_us = m_frame_stats.draw_us > measured_draw_us ? m_frame_stats.draw_us - measured_draw_us : 0;
	const unsigned long long slow_us = e2eglTraceGlSlowUs();
	const unsigned int limit = e2eglTraceGlLimit();
	const bool under_limit = !limit || m_frame_stats_index <= limit;
	const bool slow_enough = !slow_us || frame_us >= slow_us;

	if (e2eglTraceGlEnabled() && under_limit && slow_enough) {
		eDebug("[e2egl:frame] #%u frame_us=%llu draw_us=%llu other_us=%llu swap_us=%llu cap_us=%llu restore_us=%llu fill_us=%llu rect_us=%llu clear_us=%llu line_us=%llu blit_us=%llu text_build_us=%llu text_us=%llu state_us=%llu overlap_us=%llu tex_gc_us=%llu copy_us=%llu preserved=%d scene=%d anim=%d fill=%u/%u/%llupx solid=%u/%u clear=%u/%u/%llupx rect=%u/%u/%llupx grad=%u round=%u line=%u/%u blit=%u/%u/%llupx glyph=%u text_ops=%u text_batches=%u/%u text_flush=%u/%u/%u/%u/%u/%u/%u/%u text_overlap=%u/%u font_up=%u/%llupx tex_up=%u dmabuf=%u bgra=%u rgba_conv=%u clut8=%u lum8=%u tex_cache=%u/%u tex_px=%llu tex_kib=%llu copies=%u/%llupx restores=%u",
			m_frame_stats_index, frame_us, m_frame_stats.draw_us, other_us, m_frame_stats.swap_us, m_frame_stats.capture_us, m_frame_stats.restore_us,
			m_frame_stats.fill_us, m_frame_stats.rect_us, m_frame_stats.clear_us, m_frame_stats.line_us, m_frame_stats.blit_us, m_frame_stats.text_build_us, m_frame_stats.text_us,
			m_frame_stats.state_us, m_frame_stats.overlap_us, m_frame_stats.texture_gc_us, m_frame_stats.copy_us,
			m_preserved_swap ? 1 : 0, sceneFramebufferActive() ? 1 : 0, s_egl_animation_current,
			m_frame_stats.fill_ops, m_frame_stats.fill_rects, m_frame_stats.fill_pixels,
			m_frame_stats.solid_batches, m_frame_stats.solid_vertices,
			m_frame_stats.clear_ops, m_frame_stats.clear_rects, m_frame_stats.clear_pixels,
			m_frame_stats.rect_ops, m_frame_stats.rect_rects, m_frame_stats.rect_pixels,
			m_frame_stats.gradient_ops, m_frame_stats.rounded_ops,
			m_frame_stats.line_ops, m_frame_stats.line_rects,
			m_frame_stats.blit_ops, m_frame_stats.blit_rects, m_frame_stats.blit_pixels,
			m_frame_stats.glyphs, m_frame_stats.text_ops, m_frame_stats.text_batches, m_frame_stats.text_draw_rects,
			m_frame_stats.text_flush_fill, m_frame_stats.text_flush_rect, m_frame_stats.text_flush_line, m_frame_stats.text_flush_blit, m_frame_stats.text_flush_clear, m_frame_stats.text_flush_state,
			m_frame_stats.text_flush_atlas, m_frame_stats.text_flush_limit,
			m_frame_stats.text_overlap_checks, m_frame_stats.text_overlap_rect_tests,
			m_frame_stats.font_uploads, m_frame_stats.font_upload_pixels,
			m_frame_stats.texture_uploads, m_frame_stats.texture_dmabuf_uploads, m_frame_stats.texture_32_direct_uploads, m_frame_stats.texture_32_converted_uploads,
			m_frame_stats.texture_8_clut_uploads, m_frame_stats.texture_8_luma_uploads, m_frame_stats.texture_content_cache_hits, m_frame_stats.texture_content_cache_misses,
			m_frame_stats.texture_upload_pixels, m_frame_stats.texture_upload_bytes / 1024ULL,
			m_frame_stats.frame_copy_draws, m_frame_stats.frame_copy_pixels, m_frame_stats.frame_restores);
	}

#ifdef ENABLE_GLES_TESTLAB
	gRenderTest::recordFrame({{{now_us, frame_us, m_frame_stats.draw_us, m_frame_stats.swap_us,
		m_frame_stats.fill_us, m_frame_stats.rect_us, m_frame_stats.blit_us, m_frame_stats.text_us,
		m_frame_stats.copy_us, m_frame_stats.texture_upload_bytes, m_frame_stats.texture_uploads,
		m_frame_stats.ionUploads, m_frame_stats.ionAvoidedBytes, m_frame_stats.texture_8_clut_uploads,
		m_frame_stats.texture_32_converted_uploads, m_frame_stats.fill_ops, m_frame_stats.gradient_ops,
		m_frame_stats.rounded_ops, m_frame_stats.blit_ops, m_frame_stats.glyphs,
		m_frame_stats.frame_copy_draws, m_frame_stats.frame_copy_pixels, m_frame_stats.texture16Uploads,
		m_frame_stats.texture_dmabuf_uploads, m_frame_stats.nativeImportFailures, m_frame_stats.cpuUploadBytes,
		m_frame_stats.importedBytes, m_frame_stats.nativeWrites, m_frame_stats.nativeWaitUs,
		m_frame_stats.nativeSyncUs, m_frame_stats.nativeSyncFailures, m_frame_stats.nativeBytes,
		m_frame_stats.contentBlits, gContentTransition::liveBytes.load()}}});
#endif
	resetFrameStats(now_us);
}

void gEGLDC::drawRegion(const gRegion& region, const gRGB& color, bool blend, bool count_stats) {
	if (region.rects.empty())
		return;

	const bool use_blend = blend;
	if (m_fill_batch_valid && m_fill_batch_blend != use_blend)
		flushFillBatch();

	unsigned int drawn_rects = 0;
	unsigned long long drawn_pixels = 0;
	for (unsigned int i = 0; i < region.rects.size(); ++i) {
		eRect area = region.rects[i] & drawBounds();
		if (!area.empty()) {
			logColorOp("fill", area, color, use_blend);
			appendColoredRectVertices(m_fill_batch_buffer, area, color);
			if (m_fill_batch_valid)
				m_fill_batch_bounds |= area;
			else {
				m_fill_batch_bounds = area;
				m_fill_batch_color = color;
				m_fill_batch_blend = use_blend;
				m_fill_batch_valid = true;
			}
			++drawn_rects;
			drawn_pixels += rectPixels(area);
		}
	}
	if (drawn_rects && count_stats) {
		++m_frame_stats.fill_ops;
		m_frame_stats.fill_rects += drawn_rects;
		m_frame_stats.fill_pixels += drawn_pixels;
	}
}

void gEGLDC::flushFillBatch() {
	if (!m_fill_batch_valid || m_fill_batch_buffer.empty())
		return;

	e2eglScopedTimer timer(m_frame_stats.fill_us);
	if (m_fill_batch_blend) {
		glEnable(GL_BLEND);
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	} else {
		glDisable(GL_BLEND);
	}

	glDisable(GL_SCISSOR_TEST);
	m_basic_shader.drawColoredRectBatch(m_fill_batch_buffer.data(), m_fill_batch_buffer.size() / 6);
	++m_frame_stats.solid_batches;
	m_frame_stats.solid_vertices += m_fill_batch_buffer.size() / 6;

	if (m_fill_batch_blend)
		glDisable(GL_BLEND);

	m_fill_batch_buffer.clear();
	m_fill_batch_bounds = eRect::emptyRect();
	m_fill_batch_valid = false;
}

bool gEGLDC::fillBatchIntersects(const eRect& area) const {
	if (!m_fill_batch_valid || m_fill_batch_buffer.empty() || area.empty())
		return false;
	return m_fill_batch_bounds.intersects(area);
}

bool gEGLDC::fillBatchIntersects(const gRegion& region) const {
	if (!m_fill_batch_valid || m_fill_batch_buffer.empty() || region.empty())
		return false;
	if (!m_fill_batch_bounds.intersects(region.extends))
		return false;
	for (unsigned int i = 0; i < region.rects.size(); ++i) {
		if (m_fill_batch_bounds.intersects(region.rects[i]))
			return true;
	}
	return false;
}

void gEGLDC::flushFillBatchIfOverlaps(const eRect& area) {
	if (fillBatchIntersects(area))
		flushFillBatch();
}

void gEGLDC::flushFillBatchIfOverlaps(const gRegion& region) {
	if (fillBatchIntersects(region))
		flushFillBatch();
}

void gEGLDC::resetRectangleState() {
	m_border_width = 0;
	m_radius = 0;
	m_radius_edges = 0;
	m_gradient_orientation = 0;
	m_gradient_fullSize = 0;
	m_gradient_alphablend = false;
	m_gradient_colors.clear();
}

void gEGLDC::resetBlitState() {
	m_radius = 0;
	m_radius_edges = 0;
}

bool gEGLDC::textBatchIntersects(const eRect& area) {
	if (m_text_batch_buffer.empty() || !m_text_batch_bounds_valid || area.empty())
		return false;
	if (!m_text_batch_bounds.intersects(area))
		return false;
	e2eglScopedTimer timer(m_frame_stats.overlap_us);
	++m_frame_stats.text_overlap_checks;
	if (m_text_batch_rects.empty())
		return true;
	for (unsigned int i = 0; i < m_text_batch_rects.size(); ++i) {
		++m_frame_stats.text_overlap_rect_tests;
		if (m_text_batch_rects[i].intersects(area))
			return true;
	}
	return false;
}

bool gEGLDC::textBatchIntersects(const gRegion& region) {
	if (m_text_batch_buffer.empty() || !m_text_batch_bounds_valid || region.empty())
		return false;
	if (!m_text_batch_bounds.intersects(region.extends))
		return false;
	e2eglScopedTimer timer(m_frame_stats.overlap_us);
	++m_frame_stats.text_overlap_checks;
	if (m_text_batch_rects.empty()) {
		for (unsigned int i = 0; i < region.rects.size(); ++i) {
			if (m_text_batch_bounds.intersects(region.rects[i]))
				return true;
		}
		return false;
	}
	for (unsigned int i = 0; i < m_text_batch_rects.size(); ++i) {
		const eRect& text_rect = m_text_batch_rects[i];
		if (!text_rect.intersects(region.extends))
			continue;
		for (unsigned int j = 0; j < region.rects.size(); ++j) {
			++m_frame_stats.text_overlap_rect_tests;
			if (text_rect.intersects(region.rects[j]))
				return true;
		}
	}
	return false;
}

void gEGLDC::noteTextFlushReason(TextFlushReason reason) {
	switch (reason) {
		case textFlushFill:
			++m_frame_stats.text_flush_fill;
			break;
		case textFlushRectangle:
			++m_frame_stats.text_flush_rect;
			break;
		case textFlushLine:
			++m_frame_stats.text_flush_line;
			break;
		case textFlushBlit:
			++m_frame_stats.text_flush_blit;
			break;
		case textFlushClear:
			++m_frame_stats.text_flush_clear;
			break;
		case textFlushState:
			++m_frame_stats.text_flush_state;
			break;
		case textFlushAtlas:
			++m_frame_stats.text_flush_atlas;
			break;
		case textFlushLimit:
			++m_frame_stats.text_flush_limit;
			break;
	}
}

void gEGLDC::flushTextBatchForReason(TextFlushReason reason) {
	if (!m_text_batch_buffer.empty())
		noteTextFlushReason(reason);
	flushTextBatch();
}

void gEGLDC::flushTextBatchIfOverlaps(const eRect& area, TextFlushReason reason) {
	if (textBatchIntersects(area))
		flushTextBatchForReason(reason);
}

void gEGLDC::flushTextBatchIfOverlaps(const gRegion& region, TextFlushReason reason) {
	if (textBatchIntersects(region))
		flushTextBatchForReason(reason);
}

void gEGLDC::addTextBatchRect(const eRect& rect) {
	if (rect.empty())
		return;

	const size_t search_count = std::min<size_t>(m_text_batch_rects.size(), 8);
	for (size_t offset = 0; offset < search_count; ++offset) {
		eRect& existing = m_text_batch_rects[m_text_batch_rects.size() - 1 - offset];
		if (textRectsCanMerge(existing, rect)) {
			existing |= rect;
			return;
		}
	}
	m_text_batch_rects.push_back(rect);
}

eRect gEGLDC::lineDrawBounds(const gOpcode::para::pline* op) const {
	if (!op)
		return eRect::emptyRect();
	const int x1 = std::min(op->start.x(), op->end.x()) + m_current_offset.x();
	const int y1 = std::min(op->start.y(), op->end.y()) + m_current_offset.y();
	const int x2 = std::max(op->start.x(), op->end.x()) + m_current_offset.x();
	const int y2 = std::max(op->start.y(), op->end.y()) + m_current_offset.y();
	return eRect(x1, y1, x2 - x1 + 1, y2 - y1 + 1);
}

void gEGLDC::executeFillRegion(const gOpcode* op) {
	gRegion region = op->parm.fillRegion->region;
	region.moveBy(m_current_offset);
	gRegion clip = m_current_clip & region;

	drawRegion(clip, m_foreground_color_rgb);
}

void gEGLDC::executeRectangle(const gOpcode* op, const eRect& area, const gRegion& clip) {
	e2eglScopedTimer timer(m_frame_stats.rect_us);
	if (clip.rects.empty())
		return;

	++m_frame_stats.rect_ops;
	m_frame_stats.rect_rects += clip.rects.size();
	if (m_gradient_colors.size() > 0)
		++m_frame_stats.gradient_ops;
	if (m_radius > 0)
		++m_frame_stats.rounded_ops;
	for (unsigned int i = 0; i < clip.rects.size(); ++i)
		m_frame_stats.rect_pixels += rectPixels(clip.rects[i] & area);

	glEnable(GL_SCISSOR_TEST);

	if (m_border_width > 0) {
		const bool blend_border = op->parm.rectangle->useNew || m_radius > 0 || (!m_gradient_colors.empty() && m_gradient_alphablend);
		if (blend_border) {
			glEnable(GL_BLEND);
			glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		} else {
			glDisable(GL_BLEND);
		}
		const int border_width = std::min(m_border_width, std::min(area.width(), area.height()) / 2);
		// Border and fill cover disjoint parts of the pixel. Drawing a solid outer
		// rectangle first incorrectly places the border behind transparent fills.
		for (const eRect& clipped : clip.rects) {
			setGlScissor(clipped);
			m_advanced_shader.drawAdvancedRect(area.x(), area.y(), area.width(), area.height(), m_radius, m_radius_edges,
				m_gradient_colors, m_gradient_orientation, m_gradient_alphablend > 0, m_gradient_fullSize,
				colorAlpha(m_background_color_rgb), m_background_color_rgb, border_width, m_border_color);
		}
		glDisable(GL_BLEND);
		glDisable(GL_SCISSOR_TEST);
		return;
	}

	if (m_radius > 0 || m_gradient_colors.size() > 0) {
		const bool replaceCoverage = m_radius > 0 && !op->parm.rectangle->useNew && (m_gradient_colors.empty() || !m_gradient_alphablend);
		const bool blend_rect = !replaceCoverage && (op->parm.rectangle->useNew || (m_gradient_colors.size() > 0 && m_gradient_alphablend));
		if (blend_rect) {
			glEnable(GL_BLEND);
			glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		} else {
			glDisable(GL_BLEND);
		}
		int inner_radius = m_radius;
		if (m_border_width > 0)
			inner_radius = std::max(0, m_radius - m_border_width);
		if (m_gradient_colors.empty()) {
			logColorOp("rect-rounded", area, m_background_color_rgb, blend_rect);
			drawRoundedSolidRect(clip, area, inner_radius, m_radius_edges, m_background_color_rgb, replaceCoverage);
			glDisable(GL_BLEND);
			return;
		}
		for (unsigned int i = 0; i < clip.rects.size(); ++i) {
			setGlScissor(clip.rects[i]);
			logColorOp(m_gradient_colors.size() > 0 ? "rect-gradient" : "rect-rounded", area, m_background_color_rgb, blend_rect);
			m_advanced_shader.drawAdvancedRect(area.x(), area.y(), area.width(), area.height(), inner_radius, m_radius_edges, m_gradient_colors, m_gradient_orientation, m_gradient_alphablend > 0,
											   m_gradient_fullSize, colorAlpha(m_background_color_rgb), m_background_color_rgb, 0, gRGB(), replaceCoverage);
		}
		if (blend_rect)
			glDisable(GL_BLEND);
	} else {
		const bool blend_rect = op->parm.rectangle->useNew;
		if (blend_rect) {
			glEnable(GL_BLEND);
			glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		} else {
			glDisable(GL_BLEND);
		}
		std::vector<float> vertices;
		vertices.reserve(clip.rects.size() * 12);
		for (unsigned int i = 0; i < clip.rects.size(); ++i) {
			eRect draw = clip.rects[i] & area & drawBounds();
			if (!draw.empty()) {
				logColorOp("rect", draw, m_background_color_rgb, blend_rect);
				appendRectVertices(vertices, draw);
			}
		}
		if (!vertices.empty()) {
			glDisable(GL_SCISSOR_TEST);
			m_basic_shader.drawRectBatch(vertices.data(), vertices.size() / 2, colorComponent(m_background_color_rgb.r), colorComponent(m_background_color_rgb.g),
										colorComponent(m_background_color_rgb.b), colorAlpha(m_background_color_rgb));
			++m_frame_stats.solid_batches;
			m_frame_stats.solid_vertices += vertices.size() / 2;
		}
		if (blend_rect)
			glDisable(GL_BLEND);
	}

	glDisable(GL_SCISSOR_TEST);
}

void gEGLDC::drawRoundedSolidRect(const gRegion& clip, const eRect& area, int radius, int edges, const gRGB& color, bool replaceCoverage) {
	// Only the corner squares need the coverage shader, inside the rest it outputs the plain colour.
	const int corner = (int)std::ceil(std::min((float)radius, std::min(area.width(), area.height()) * 0.5f));
	const int left = area.left();
	const int top = area.top();
	const int right = area.right();
	const int bottom = area.bottom();
	// On an odd side with the radius at least half of it, the corner squares would
	// share the middle row or column. The bottom and right pieces end one short
	// there, so every pixel is drawn once; coverage comes from the whole shape.
	const int corner_right = std::min(corner, area.width() - corner);
	const int corner_bottom = std::min(corner, area.height() - corner);
	const eRect corners[4] = {
		(edges & 1) ? eRect(left, top, corner, corner) : eRect(),
		(edges & 2) ? eRect(right - corner_right, top, corner_right, corner) : eRect(),
		(edges & 4) ? eRect(left, bottom - corner_bottom, corner, corner_bottom) : eRect(),
		(edges & 8) ? eRect(right - corner_right, bottom - corner_bottom, corner_right, corner_bottom) : eRect()};
	const int top_left = corners[0].empty() ? left : left + corner;
	const int top_right = corners[1].empty() ? right : right - corner_right;
	const int bottom_left = corners[2].empty() ? left : left + corner;
	const int bottom_right = corners[3].empty() ? right : right - corner_right;
	const eRect bands[3] = {
		eRect(top_left, top, top_right - top_left, corner),
		eRect(left, top + corner, area.width(), area.height() - corner - corner_bottom),
		eRect(bottom_left, bottom - corner_bottom, bottom_right - bottom_left, corner_bottom)};

	std::vector<float>& bands_out = m_rounded_band_vertices;
	std::vector<float>& corners_out = m_rounded_corner_vertices;
	bands_out.clear();
	corners_out.clear();
	// The pieces are disjoint and cut to visible pixels, so no draw needs a scissor.
	glDisable(GL_SCISSOR_TEST);
	for (const eRect& clip_rect : clip.rects) {
		const eRect visible = clip_rect & area & drawBounds();
		if (visible.empty())
			continue;
		for (const eRect& band : bands) {
			const eRect draw = band & visible;
			if (!draw.empty())
				appendRectVertices(bands_out, draw);
		}
		for (const eRect& corner_rect : corners) {
			const eRect draw = corner_rect & visible;
			if (!draw.empty())
				appendRectVertices(corners_out, draw);
		}
	}
	if (!corners_out.empty())
		m_advanced_shader.drawAdvancedRect(area.x(), area.y(), area.width(), area.height(), radius, edges, std::vector<gRGB>(), 0, false, 0, colorAlpha(color), color, 0, gRGB(),
			replaceCoverage, corners_out.data(), corners_out.size() / 2);
	if (!bands_out.empty()) {
		m_basic_shader.drawRectBatch(bands_out.data(), bands_out.size() / 2, colorComponent(color.r), colorComponent(color.g), colorComponent(color.b), colorAlpha(color));
		++m_frame_stats.solid_batches;
		m_frame_stats.solid_vertices += bands_out.size() / 2;
	}
}

void gEGLDC::executeClear(const gOpcode*) {
	e2eglScopedTimer timer(m_frame_stats.clear_us);
	if (m_background_color_rgb.a == 255) {
		const eRect full_frame = drawBounds();
		++m_frame_stats.clear_ops;
		glDisable(GL_BLEND);
		if (regionCoversRect(m_current_clip, full_frame)) {
			glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
			glDisable(GL_SCISSOR_TEST);
			logColorOp("clear-transparent", full_frame, m_background_color_rgb, false);
			glClear(GL_COLOR_BUFFER_BIT);
			++m_frame_stats.clear_rects;
			m_frame_stats.clear_pixels += rectPixels(full_frame);
			return;
		}

		if (currentFramebufferUsesSurface()) {
			for (unsigned int i = 0; i < m_current_clip.rects.size(); ++i) {
				eRect area = m_current_clip.rects[i] & full_frame;
				if (!area.empty()) {
					logColorOp("clear-transparent-rect", area, m_background_color_rgb, false);
					++m_frame_stats.clear_rects;
					m_frame_stats.clear_pixels += rectPixels(area);
				}
			}
			drawRegion(m_current_clip, m_background_color_rgb, false, false);
			return;
		}

		glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
		{
			glEnable(GL_SCISSOR_TEST);
			for (unsigned int i = 0; i < m_current_clip.rects.size(); ++i) {
				eRect area = m_current_clip.rects[i] & full_frame;
				if (!area.empty()) {
					setGlScissor(area);
					logColorOp("clear-transparent", area, m_background_color_rgb, false);
					glClear(GL_COLOR_BUFFER_BIT);
					++m_frame_stats.clear_rects;
					m_frame_stats.clear_pixels += rectPixels(area);
				}
			}
			glDisable(GL_SCISSOR_TEST);
		}
		return;
	}

	++m_frame_stats.clear_ops;
	drawRegion(m_current_clip, m_background_color_rgb);
}

void gEGLDC::executeLine(const gOpcode* op) {
	e2eglScopedTimer timer(m_frame_stats.line_us);
	if (m_current_clip.rects.empty())
		return;

	++m_frame_stats.line_ops;
	m_frame_stats.line_rects += m_current_clip.rects.size();

	const bool blend_line = colorAlpha(m_foreground_color_rgb) < 1.0f;
	if (blend_line) {
		glEnable(GL_BLEND);
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	} else {
		glDisable(GL_BLEND);
	}
	glEnable(GL_SCISSOR_TEST);
	for (unsigned int i = 0; i < m_current_clip.rects.size(); ++i) {
		setGlScissor(m_current_clip.rects[i]);
		m_basic_shader.drawLine(op->parm.line->start.x() + m_current_offset.x(), op->parm.line->start.y() + m_current_offset.y(), op->parm.line->end.x() + m_current_offset.x(),
								op->parm.line->end.y() + m_current_offset.y(), colorComponent(m_foreground_color_rgb.r), colorComponent(m_foreground_color_rgb.g),
								colorComponent(m_foreground_color_rgb.b), colorAlpha(m_foreground_color_rgb));
	}
	glDisable(GL_SCISSOR_TEST);
	if (blend_line)
		glDisable(GL_BLEND);
}

void gEGLDC::executeBlit(const gOpcode* opcode) {
	const gOpcode::para::pblit* op = opcode->parm.blit;
	if (!op->pixmap || !op->pixmap->surface)
		return;

	const eSize src_size = op->pixmap->size();
	if (src_size.isEmpty())
		return;

	int flags = op->flags;
	if (!op->pixmap->surface->transparent)
		flags &= ~(gPixmap::blitAlphaTest | gPixmap::blitAlphaBlend);

	eRect pos = op->position;
	pos.moveBy(m_current_offset);

	if (!(flags & gPixmap::blitScale)) {
		if (op->position.size().isValid()) {
			if (flags & gPixmap::blitHAlignCenter)
				pos.setLeft(pos.left() + (op->position.width() - src_size.width()) / 2);
			else if (flags & gPixmap::blitHAlignRight)
				pos.setLeft(pos.right() - src_size.width());

			if (flags & gPixmap::blitVAlignCenter)
				pos.setTop(pos.top() + (op->position.height() - src_size.height()) / 2);
			else if (flags & gPixmap::blitVAlignBottom)
				pos.setTop(pos.bottom() - src_size.height());
		}
		pos.setWidth(src_size.width());
		pos.setHeight(src_size.height());
	} else if (pos.size() == src_size) {
		flags &= ~gPixmap::blitScale;
	} else if (!pos.size().isEmpty()) {
		if (flags & gPixmap::blitKeepAspectRatio) {
			const int scaled_width_by_height = src_size.width() * pos.height() / src_size.height();
			const int scaled_height_by_width = src_size.height() * pos.width() / src_size.width();
			if (scaled_width_by_height <= pos.width()) {
				int old_width = pos.width();
				pos.setWidth(scaled_width_by_height);
				if (flags & gPixmap::blitHAlignCenter)
					pos.moveBy((old_width - pos.width()) / 2, 0);
				else if (flags & gPixmap::blitHAlignRight)
					pos.moveBy(old_width - pos.width(), 0);
			} else {
				int old_height = pos.height();
				pos.setHeight(scaled_height_by_width);
				if (flags & gPixmap::blitVAlignCenter)
					pos.moveBy(0, (old_height - pos.height()) / 2);
				else if (flags & gPixmap::blitVAlignBottom)
					pos.moveBy(0, old_height - pos.height());
			}
		}
	}

	if (op->clip.valid()) {
		eRect clip = op->clip;
		clip.moveBy(m_current_offset);
		m_draw_clip.intersect(m_current_clip, clip);
	} else {
		m_draw_clip = m_current_clip;
	}

	const bool has_clip = !m_draw_clip.rects.empty();
	const eRect visible = pos & drawBounds();
	// Keep the clip rectangles separate. Scaled blits round source
	// coordinates for each rectangle independently.
	auto out = m_draw_clip.rects.begin();
	eRect bounds;
	for (const eRect& rect : m_draw_clip.rects) {
		const eRect clipped = rect & visible;
		if (!clipped.empty()) {
			*out++ = clipped;
			bounds |= clipped;
		}
	}
	m_draw_clip.rects.erase(out, m_draw_clip.rects.end());
	m_draw_clip.extends = bounds.valid() ? bounds : eRect::emptyRect();
	flushTextBatchIfOverlaps(m_draw_clip, textFlushBlit);
	flushFillBatchIfOverlaps(m_draw_clip);

	e2eglScopedTimer timer(m_frame_stats.blit_us);
	const GLuint tex_id = m_texture_manager.getTexture(op->pixmap);
	if (!tex_id || pos.empty() || !has_clip)
		return;

	++m_frame_stats.blit_ops;

	bool enable_blend = (flags & gPixmap::blitAlphaBlend) || m_radius > 0;
	if (enable_blend) {
		glEnable(GL_BLEND);
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	} else {
		glDisable(GL_BLEND);
	}

	const bool alpha_texture = flags & (gPixmap::blitAlphaTest | gPixmap::blitAlphaBlend);
	m_texture_manager.setTextureFiltering(tex_id, !alpha_texture);
	const int alpha_test = gTextureShader::alphaTestMode(flags & gPixmap::blitAlphaTest, flags & gPixmap::blitScale, op->pixmap->surface->bpp == 8);

	glEnable(GL_SCISSOR_TEST);
	for (const eRect& area : m_draw_clip.rects) {
		eRect srcarea = area;
		srcarea.moveBy(-pos.x(), -pos.y());

		if (flags & gPixmap::blitScale) {
			srcarea = eRect(srcarea.x() * src_size.width() / pos.width(), srcarea.y() * src_size.height() / pos.height(), std::max(1, srcarea.width() * src_size.width() / pos.width()),
							std::max(1, srcarea.height() * src_size.height() / pos.height()));
		}

		srcarea &= eRect(ePoint(0, 0), src_size);
		if (srcarea.empty())
			continue;

		const float u0 = (float)srcarea.left() / (float)src_size.width();
		const float v0 = (float)srcarea.top() / (float)src_size.height();
		const float u1 = (float)srcarea.right() / (float)src_size.width();
		const float v1 = (float)srcarea.bottom() / (float)src_size.height();
		const bool luma_texture = op->pixmap->surface->bpp == 8 && !op->pixmap->surface->clut.data;

		setGlScissor(area);
		logBlitOp("blit", area, srcarea, op->pixmap, flags);
		m_texture_shader.drawTexture(area.x(), area.y(), area.width(), area.height(), tex_id, 1.0f, m_radius, m_radius_edges, u0, v0, u1, v1, alpha_test,
			luma_texture, pos.x(), pos.y(), pos.width(), pos.height());
		++m_frame_stats.blit_rects;
		m_frame_stats.blit_pixels += rectPixels(area);
	}
	glDisable(GL_SCISSOR_TEST);

	if (enable_blend) {
		glDisable(GL_BLEND);
	}
}

void gEGLDC::fillTextBackground(const gRegion& clip) {
	flushTextBatchIfOverlaps(clip, textFlushFill);
	drawRegion(clip, m_foreground_color_rgb);
}

void gEGLDC::drawPixmap(gPixmap* pixmap, const eRect& pos, int flags) {
	e2eglScopedTimer timer(m_frame_stats.blit_us);
	if (!pixmap || !pixmap->surface || pos.empty())
		return;

	eSize src_size = pixmap->size();
	if (src_size.isEmpty())
		return;

	eRect dest = pos;
	if (!(flags & gPixmap::blitScale)) {
		dest.setWidth(src_size.width());
		dest.setHeight(src_size.height());
	} else if (dest.size().isEmpty()) {
		dest.setWidth(src_size.width());
		dest.setHeight(src_size.height());
		flags &= ~gPixmap::blitScale;
	}

	GLuint tex_id = m_texture_manager.getTexture(pixmap);
	if (!tex_id)
		return;

	eRect area = dest & drawBounds();
	if (!(flags & gPixmap::blitScale) && pos.size().isValid())
		area &= pos;
	if (area.empty())
		return;

	flushFillBatchIfOverlaps(area);

	eRect srcarea = area;
	srcarea.moveBy(-dest.x(), -dest.y());
	if (flags & gPixmap::blitScale) {
		srcarea = eRect(srcarea.x() * src_size.width() / dest.width(), srcarea.y() * src_size.height() / dest.height(), std::max(1, srcarea.width() * src_size.width() / dest.width()),
						std::max(1, srcarea.height() * src_size.height() / dest.height()));
	}
	srcarea &= eRect(ePoint(0, 0), src_size);
	if (srcarea.empty())
		return;

	const float u0 = (float)srcarea.left() / (float)src_size.width();
	const float v0 = (float)srcarea.top() / (float)src_size.height();
	const float u1 = (float)srcarea.right() / (float)src_size.width();
	const float v1 = (float)srcarea.bottom() / (float)src_size.height();
	const bool luma_texture = pixmap->surface->bpp == 8 && !pixmap->surface->clut.data;

	const bool blend = flags & gPixmap::blitAlphaBlend;
	if (blend) {
		glEnable(GL_BLEND);
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	} else {
		glDisable(GL_BLEND);
	}

	const bool alpha_texture = flags & (gPixmap::blitAlphaTest | gPixmap::blitAlphaBlend);
	m_texture_manager.setTextureFiltering(tex_id, !alpha_texture);

	glEnable(GL_SCISSOR_TEST);
	setGlScissor(area);
	logBlitOp("drawPixmap", area, srcarea, pixmap, flags);
	const int alpha_test = gTextureShader::alphaTestMode(flags & gPixmap::blitAlphaTest, (flags & gPixmap::blitScale) && dest.size() != src_size, pixmap->surface->bpp == 8);
	m_texture_shader.drawTexture(area.x(), area.y(), area.width(), area.height(), tex_id, 1.0f, 0.0f, 0, u0, v0, u1, v1, alpha_test, luma_texture);
	glDisable(GL_SCISSOR_TEST);
	++m_frame_stats.blit_ops;
	++m_frame_stats.blit_rects;
	m_frame_stats.blit_pixels += rectPixels(area);

	if (blend)
		glDisable(GL_BLEND);
}

bool gEGLDC::readFramebufferRegion(const eRect& pos, gPixmap* pixmap) {
	if (!pixmap || !pixmap->surface || pixmap->surface->bpp != 32 || pos.empty())
		return false;

	flushFillBatchIfOverlaps(pos);

	const int width = std::min(pos.width(), pixmap->size().width());
	const int height = std::min(pos.height(), pixmap->size().height());
	if (width <= 0 || height <= 0)
		return false;

	gUnmanagedSurface* surface = pixmap->surface;
	m_texture_manager.prepareSurface(surface);
	if (surface->gl_texture_id) {
		m_texture_manager.queueForDeletion(surface->gl_texture_id);
		surface->gl_texture_id = 0;
	}

	const bool scene_framebuffer = sceneFramebufferActive();
	const bool scaled_scene_framebuffer = scene_framebuffer && sceneFramebufferUsesSurfaceScale();
	const bool window_framebuffer = !scene_framebuffer && currentFramebufferUsesSurface();
	const eRect logical_read(pos.x(), pos.y(), width, height);
	const eRect framebuffer_read = scaled_scene_framebuffer ? logicalToSceneRect(logical_read) :
		(window_framebuffer ? logicalToSurfaceRect(logical_read) : logical_read);
	const int read_x0 = framebuffer_read.x();
	const int read_y0 = framebuffer_read.y();
	const int read_width = framebuffer_read.width();
	const int read_height = framebuffer_read.height();
	const int read_y1 = read_y0 + read_height;
	const int framebuffer_height = scene_framebuffer ? m_scene_frame_height : (window_framebuffer ? surfaceHeight() : m_height);
	if (read_width <= 0 || read_height <= 0 || framebuffer_height <= 0)
		return false;

	std::vector<uint8_t> rgba(read_width * read_height * 4);
	const GLuint previous_framebuffer = m_bound_framebuffer;
	if (scene_framebuffer)
		bindFramebuffer(m_scene_framebuffer);
	glReadPixels(read_x0, framebuffer_height - read_y1, read_width, read_height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
	if (scene_framebuffer)
		bindFramebuffer(previous_framebuffer);

	const bool scale_readback = scaled_scene_framebuffer || window_framebuffer;
	for (int y = 0; y < height; ++y) {
		uint8_t* dst = (uint8_t*)surface->data + y * surface->stride;
		const int src_y_top = scale_readback ? std::min(read_height - 1, (int)(((long long)y * read_height) / height)) : y;
		const uint8_t* src_row = rgba.data() + (read_height - 1 - src_y_top) * read_width * 4;
		for (int x = 0; x < width; ++x) {
			const int src_x = scale_readback ? std::min(read_width - 1, (int)(((long long)x * read_width) / width)) : x;
			const uint8_t* src = src_row + src_x * 4;
			dst[x * 4 + 0] = src[2];
			dst[x * 4 + 1] = src[1];
			dst[x * 4 + 2] = src[0];
			dst[x * 4 + 3] = src[3];
		}
	}

	return true;
}

bool gEGLDC::readOSDToBGRA(std::vector<unsigned char>& pixels, int& width, int& height) {
	bool result = false;
	if (runOnRenderThread([&]() { result = readOSDToBGRA(pixels, width, height); }))
		return result;

	pixels.clear();
	width = 0;
	height = 0;

	std::lock_guard<std::recursive_mutex> lock(m_egl_mutex);
	endTextureTarget();
	if (!isInitialized() || m_egl_display == EGL_NO_DISPLAY || m_egl_surface == EGL_NO_SURFACE || m_egl_context == EGL_NO_CONTEXT)
		return false;

	bool already_current;
	if (!makeCurrent(&already_current))
		return false;

	flushFillBatch();
	flushTextBatch();

	const GLuint previous_framebuffer = m_bound_framebuffer;
	GLint previous_pack_alignment = 0;
	glGetIntegerv(GL_PACK_ALIGNMENT, &previous_pack_alignment);

	const bool read_scene_framebuffer = sceneFramebufferActive();
	int read_width = 0;
	int read_height = 0;
	if (read_scene_framebuffer) {
		bindFramebuffer(m_scene_framebuffer);
		width = m_width;
		height = m_height;
		read_width = m_scene_frame_width;
		read_height = m_scene_frame_height;
	} else {
		bindFramebuffer(0);
		width = surfaceWidth();
		height = surfaceHeight();
		read_width = width;
		read_height = height;
	}

	if (width <= 0 || height <= 0 || read_width <= 0 || read_height <= 0) {
		bindFramebuffer(previous_framebuffer);
		glPixelStorei(GL_PACK_ALIGNMENT, previous_pack_alignment);
		if (!already_current)
			releaseCurrent();
		return false;
	}

	std::vector<uint8_t> rgba((size_t)read_width * (size_t)read_height * 4U);
	gles::takeErrors("before OSD readback");
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glFinish();
	glReadPixels(0, 0, read_width, read_height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
	const GLenum error = gles::takeErrors("OSD readback");

	bindFramebuffer(previous_framebuffer);
	glPixelStorei(GL_PACK_ALIGNMENT, previous_pack_alignment);
	if (!already_current)
		releaseCurrent();

	if (error != GL_NO_ERROR) {
		width = 0;
		height = 0;
		return false;
	}

	pixels.resize((size_t)width * (size_t)height * 4U);
	for (int y = 0; y < height; ++y) {
		const int src_y = std::min(read_height - 1, (int)(((long long)y * read_height) / height));
		const uint8_t* src_row = rgba.data() + (size_t)(read_height - 1 - src_y) * (size_t)read_width * 4U;
		uint8_t* dst_row = pixels.data() + (size_t)y * (size_t)width * 4U;
		for (int x = 0; x < width; ++x) {
			const int src_x = std::min(read_width - 1, (int)(((long long)x * read_width) / width));
			const uint8_t* src = src_row + (size_t)src_x * 4U;
			uint8_t* dst = dst_row + (size_t)x * 4U;
			const unsigned int alpha = src[3];
			unsigned int red = src[0];
			unsigned int green = src[1];
			unsigned int blue = src[2];
			if (alpha == 0) {
				red = green = blue = 0;
			} else if (alpha < 255) {
				red = std::min(255U, (red * 255U + alpha / 2U) / alpha);
				green = std::min(255U, (green * 255U + alpha / 2U) / alpha);
				blue = std::min(255U, (blue * 255U + alpha / 2U) / alpha);
			}
			dst[0] = (uint8_t)blue;
			dst[1] = (uint8_t)green;
			dst[2] = (uint8_t)red;
			dst[3] = (uint8_t)alpha;
		}
	}

	return true;
}

bool gEGLDC::writeCaptureFrame(int client_fd) {
	std::vector<unsigned char> pixels;
	int width = 0;
	int height = 0;
	if (!readOSDToBGRA(pixels, width, height))
		return false;

	E2EGLCaptureHeader header;
	memset(&header, 0, sizeof(header));
	memcpy(header.magic, E2EGL_CAPTURE_MAGIC, sizeof(header.magic));
	header.width = (uint32_t)width;
	header.height = (uint32_t)height;
	header.stride = (uint32_t)width * 4U;
	header.format = E2EGL_CAPTURE_FORMAT_BGRA;

	return e2eglWriteAll(client_fd, &header, sizeof(header)) && e2eglWriteAll(client_fd, pixels.data(), pixels.size());
}

void gEGLDC::startCaptureServer() {
	if (m_capture_thread_started || m_capture_socket_fd >= 0)
		return;

	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0) {
		eDebug("[gEGLDC] failed to create e2egl capture socket: %m");
		return;
	}

	const int flags = fcntl(fd, F_GETFD);
	if (flags >= 0)
		fcntl(fd, F_SETFD, flags | FD_CLOEXEC);

	unlink(E2EGL_CAPTURE_SOCKET);

	struct sockaddr_un addr;
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	strncpy(addr.sun_path, E2EGL_CAPTURE_SOCKET, sizeof(addr.sun_path) - 1);

	if (bind(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
		eDebug("[gEGLDC] failed to bind e2egl capture socket %s: %m", E2EGL_CAPTURE_SOCKET);
		close(fd);
		return;
	}

	if (listen(fd, 2) < 0) {
		eDebug("[gEGLDC] failed to listen on e2egl capture socket %s: %m", E2EGL_CAPTURE_SOCKET);
		close(fd);
		unlink(E2EGL_CAPTURE_SOCKET);
		return;
	}

	m_capture_socket_fd = fd;
	m_capture_thread_stop = false;
	if (pthread_create(&m_capture_thread, nullptr, &gEGLDC::captureServerThreadEntry, this) != 0) {
		eDebug("[gEGLDC] failed to start e2egl capture thread");
		close(fd);
		unlink(E2EGL_CAPTURE_SOCKET);
		m_capture_socket_fd = -1;
		return;
	}

	m_capture_thread_started = true;
	eDebug("[gEGLDC] e2egl OSD capture socket active: %s", E2EGL_CAPTURE_SOCKET);
}

void gEGLDC::stopCaptureServer() {
	m_capture_thread_stop = true;
	if (m_capture_thread_started) {
		pthread_join(m_capture_thread, nullptr);
		m_capture_thread_started = false;
	}
	if (m_capture_socket_fd >= 0) {
		close(m_capture_socket_fd);
		m_capture_socket_fd = -1;
	}
	unlink(E2EGL_CAPTURE_SOCKET);
}

void* gEGLDC::captureServerThreadEntry(void* arg) {
	static_cast<gEGLDC*>(arg)->captureServerThread();
	return nullptr;
}

void gEGLDC::captureServerThread() {
	while (!m_capture_thread_stop) {
		const int fd = m_capture_socket_fd;
		if (fd < 0)
			break;

		struct pollfd pfd;
		pfd.fd = fd;
		pfd.events = POLLIN;
		pfd.revents = 0;
		const int poll_result = poll(&pfd, 1, 100);
		if (poll_result < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (poll_result == 0 || !(pfd.revents & POLLIN))
			continue;
		if (m_capture_thread_stop)
			break;

		const int client_fd = accept(fd, nullptr, nullptr);
		if (client_fd < 0) {
			if (errno == EINTR)
				continue;
			if (!m_capture_thread_stop)
				eDebug("[gEGLDC] e2egl capture accept failed: %m");
			continue;
		}

		struct timeval timeout;
		timeout.tv_sec = 2;
		timeout.tv_usec = 0;
		setsockopt(client_fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
		if (!writeCaptureFrame(client_fd))
			eDebug("[gEGLDC] e2egl capture request failed");
		close(client_fd);
	}
}

eRect gEGLDC::clampToScreen(const eRect& rect) const {
	return rect & eRect(0, 0, m_width, m_height);
}

void gEGLDC::deleteFrameTextures() {
	m_deferred_restore = {};
	// A resize invalidates the capture slots; drop the snapshot without rebinding.
	if (m_animation_deadline && m_event_animation.scene) {
		m_scene_animation_old_texture = 0;
		m_scene_animation_old_valid = false;
	}
	m_last_frame_presented = false;
	// Otherwise the bar stays in the surface.
	if (selectionDamageGesture() && eglGetCurrentContext() == m_egl_context && m_egl_context != EGL_NO_CONTEXT)
		eraseSelectionBar();
	completeAnimation(m_event_animation.completion);
	m_animation_deadline = 0;
	m_event_animation.effect.reset();
	m_event_animation.selection = nullptr;
	m_selection.reset();
	if (!isInitialized()) {
		m_last_frame_texture = 0;
		m_animation_frame_texture = 0;
		m_last_frame_valid = false;
		m_frame_restore_pending = false;
		m_frame_texture_surface = false;
		m_frame_texture_scene_scaled = false;
		m_frame_texture_width = m_width;
		m_frame_texture_height = m_height;
		return;
	}

	GLuint textures[2];
	GLsizei count = 0;
	if (m_last_frame_texture)
		textures[count++] = m_last_frame_texture;
	if (m_animation_frame_texture)
		textures[count++] = m_animation_frame_texture;
	if (count)
		glDeleteTextures(count, textures);

	m_last_frame_texture = 0;
	m_animation_frame_texture = 0;
	m_last_frame_valid = false;
	m_frame_restore_pending = false;
	m_frame_texture_surface = false;
	m_frame_texture_scene_scaled = false;
	m_frame_texture_width = m_width;
	m_frame_texture_height = m_height;
}

bool gEGLDC::sceneFramebufferWanted() const {
#ifdef DREAMNEXTGEN
	return true;
#elif defined(HAVE_VUPLUS_EGL) || defined(HAVE_VUPLUS_MIPSEL_EGL) || defined(HAVE_NXPL_EGL) || defined(HAVE_V3DPLATFORM_EGL) || defined(HAVE_AMLOGIC_FBDEV) || defined(HAVE_HISILICON_EGL) || defined(HAVE_DREAMBCM_EGL)
	if (e2eglForceDestroyedSwap())
		return true;
	return !m_preserved_swap;
#elif defined(HAVE_LIBSDL)
	// Mesa reports EGL_BUFFER_PRESERVED without preserving the back buffer;
	// dirty-region repaints need a persistent scene target.
	return true;
#else
	return false;
#endif
}

bool gEGLDC::sceneFramebufferActive() const {
	return sceneFramebufferWanted() && m_scene_framebuffer && m_scene_frame_texture &&
		m_scene_frame_width == sceneFramebufferWidth() && m_scene_frame_height == sceneFramebufferHeight();
}

bool gEGLDC::sceneFramebufferUsesSurfaceScale() const {
	return m_max_texture_size > 0 &&
		(m_width > m_max_texture_size || m_height > m_max_texture_size) &&
		surfaceWidth() > 0 && surfaceHeight() > 0 &&
		surfaceWidth() <= m_max_texture_size && surfaceHeight() <= m_max_texture_size;
}

int gEGLDC::sceneFramebufferWidth() const {
	return sceneFramebufferUsesSurfaceScale() ? surfaceWidth() : m_width;
}

int gEGLDC::sceneFramebufferHeight() const {
	return sceneFramebufferUsesSurfaceScale() ? surfaceHeight() : m_height;
}

eRect gEGLDC::logicalToSceneRect(const eRect& rect) const {
	if (m_width <= 0 || m_height <= 0 || rect.empty())
		return eRect();

	const int scene_width = m_scene_frame_width > 0 ? m_scene_frame_width : sceneFramebufferWidth();
	const int scene_height = m_scene_frame_height > 0 ? m_scene_frame_height : sceneFramebufferHeight();
	const int sx0 = divFloorSigned((long long)rect.x() * scene_width, m_width);
	const int sy0 = divFloorSigned((long long)rect.y() * scene_height, m_height);
	const int sx1 = divCeilSigned((long long)(rect.x() + rect.width()) * scene_width, m_width);
	const int sy1 = divCeilSigned((long long)(rect.y() + rect.height()) * scene_height, m_height);
	return eRect(sx0, sy0, std::max(0, sx1 - sx0), std::max(0, sy1 - sy0));
}

bool gEGLDC::currentFramebufferIsScene() const {
	return m_bound_framebuffer && sceneFramebufferActive() && m_bound_framebuffer == m_scene_framebuffer;
}

#ifdef GEGLDC_CHECK_STATE
unsigned int gEGLDC::s_tracked_state_mismatches = 0;

void gEGLDC::checkTrackedState() {
	GLint framebuffer = 0;
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
	if ((GLuint)framebuffer != m_bound_framebuffer) {
		if (!s_tracked_state_mismatches++)
			eWarning("[gEGLDC] tracked framebuffer %u, GL has %d", m_bound_framebuffer, framebuffer);
		m_bound_framebuffer = framebuffer;
	}
	// A texture target has its own viewport and restores this one.
	if (!m_scene_viewport_set || m_texture_target_surface)
		return;
	GLint viewport[4] = {};
	glGetIntegerv(GL_VIEWPORT, viewport);
	if (viewport[0] || viewport[1] || viewport[2] != m_scene_frame_width || viewport[3] != m_scene_frame_height) {
		if (!s_tracked_state_mismatches++)
			eWarning("[gEGLDC] tracked scene viewport %dx%d, GL has %d,%d %dx%d", m_scene_frame_width,
				m_scene_frame_height, viewport[0], viewport[1], viewport[2], viewport[3]);
		m_scene_viewport_set = false;
	}
}
#endif

void gEGLDC::bindFramebuffer(GLuint framebuffer) {
	glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
	m_bound_framebuffer = framebuffer;
}

void gEGLDC::bindWindowFramebuffer() {
#ifdef DREAMNEXTGEN
	m_fb_output.waitBackPage();
	// A deferred page binds the existing pbuffer instead of scanout memory.
	bindFramebuffer(m_fb_output.backFramebuffer());
#else
	bindFramebuffer(0);
#endif
	applyWindowViewport();
}

void gEGLDC::bindAnimationFramebuffer() {
#ifdef DREAMNEXTGEN
	// The page is scanned out top-down, so draw the animation with a top-down viewport and projection.
	m_fb_output.waitBackPage();
	bindFramebuffer(m_fb_output.backFramebuffer());
	const eRect dst = osdDestinationSurface();
	glViewport(dst.x(), dst.y(), dst.width(), dst.height());
	m_scene_viewport_set = false;
	m_texture_shader.setFramebufferResolution((float)m_width, (float)m_height);
	m_advanced_shader.setFramebufferResolution((float)m_width, (float)m_height);
	m_top_down = true;
#else
	bindWindowFramebuffer();
#endif
}

bool gEGLDC::presentAnimationFrame() {
#ifdef DREAMNEXTGEN
	m_texture_shader.setResolution((float)m_width, (float)m_height);
	m_advanced_shader.setResolution((float)m_width, (float)m_height);
	m_top_down = false;
#endif
	return swapWindowFramebuffer();
}

eRect gEGLDC::osdDestinationLogical() const {
	const int width = m_osd_width > 0 ? m_osd_width : m_width;
	const int height = m_osd_height > 0 ? m_osd_height : m_height;
	return eRect(m_osd_left, m_osd_top, std::max(1, width), std::max(1, height));
}

eRect gEGLDC::osdDestinationSurface() const {
	const eRect dst = osdDestinationLogical();
	const int sx0 = scaleSurfaceFloorX(dst.x());
	const int sy0 = scaleSurfaceFloorY(dst.y());
	const int sx1 = scaleSurfaceCeilX(dst.x() + dst.width());
	const int sy1 = scaleSurfaceCeilY(dst.y() + dst.height());
	return eRect(sx0, sy0, std::max(1, sx1 - sx0), std::max(1, sy1 - sy0));
}

eRect gEGLDC::logicalToSurfaceRect(const eRect& rect) const {
	if (m_width <= 0 || m_height <= 0 || rect.empty())
		return eRect();

	const eRect dst = osdDestinationSurface();
	const int sx0 = dst.x() + divFloorSigned((long long)rect.x() * dst.width(), m_width);
	const int sy0 = dst.y() + divFloorSigned((long long)rect.y() * dst.height(), m_height);
	const int sx1 = dst.x() + divCeilSigned((long long)(rect.x() + rect.width()) * dst.width(), m_width);
	const int sy1 = dst.y() + divCeilSigned((long long)(rect.y() + rect.height()) * dst.height(), m_height);
	return eRect(sx0, sy0, std::max(0, sx1 - sx0), std::max(0, sy1 - sy0));
}

void gEGLDC::applyWindowViewport() {
	const eRect dst = osdDestinationSurface();
	glViewport(dst.x(), surfaceHeight() - (dst.y() + dst.height()), dst.width(), dst.height());
	m_scene_viewport_set = false;
}

bool gEGLDC::ensureSceneFramebufferObject(GLuint& texture, GLuint& framebuffer, bool& valid, int width, int height, const char* label) {
	if (width <= 0 || height <= 0)
		return false;

	if (texture && framebuffer)
		return true;

	GLuint previous_framebuffer = m_bound_framebuffer;
	GLint previous_texture = 0;
	GLint previous_viewport[4] = {0, 0, 0, 0};
	GLboolean scissor_enabled = glIsEnabled(GL_SCISSOR_TEST);
	GLboolean blend_enabled = glIsEnabled(GL_BLEND);
	GLfloat previous_clear_color[4] = {0.0f, 0.0f, 0.0f, 0.0f};

	glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous_texture);
	glGetIntegerv(GL_VIEWPORT, previous_viewport);
	glGetFloatv(GL_COLOR_CLEAR_VALUE, previous_clear_color);

	gles::takeErrors("before scene framebuffer");

	if ((texture && !framebuffer) || (!texture && framebuffer)) {
		if (framebuffer) {
			if (previous_framebuffer == framebuffer) {
				bindFramebuffer(0);
				previous_framebuffer = 0;
			}
			glDeleteFramebuffers(1, &framebuffer);
		}
		if (texture)
			glDeleteTextures(1, &texture);
		texture = 0;
		framebuffer = 0;
		valid = false;
	}

	GLuint new_texture = 0;
	GLuint new_framebuffer = 0;
	glGenTextures(1, &new_texture);
	glBindTexture(GL_TEXTURE_2D, new_texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

	glGenFramebuffers(1, &new_framebuffer);
	bindFramebuffer(new_framebuffer);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, new_texture, 0);
	const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
	const GLenum error = gles::takeErrors("scene framebuffer");

	if (status != GL_FRAMEBUFFER_COMPLETE || error != GL_NO_ERROR) {
		eDebug("[gEGLDC] %s framebuffer unavailable status=0x%x error=0x%x", label, status, error);
		bindFramebuffer(previous_framebuffer);
		glBindTexture(GL_TEXTURE_2D, previous_texture);
		if (new_framebuffer)
			glDeleteFramebuffers(1, &new_framebuffer);
		if (new_texture)
			glDeleteTextures(1, &new_texture);
		texture = 0;
		framebuffer = 0;
		valid = false;
		return false;
	}

	texture = new_texture;
	framebuffer = new_framebuffer;

	glViewport(0, 0, width, height);
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_BLEND);
	glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
	glClear(GL_COLOR_BUFFER_BIT);
	valid = true;

	if (blend_enabled)
		glEnable(GL_BLEND);
	else
		glDisable(GL_BLEND);
	if (scissor_enabled)
		glEnable(GL_SCISSOR_TEST);
	else
		glDisable(GL_SCISSOR_TEST);
	glClearColor(previous_clear_color[0], previous_clear_color[1], previous_clear_color[2], previous_clear_color[3]);
	glViewport(previous_viewport[0], previous_viewport[1], previous_viewport[2], previous_viewport[3]);
	bindFramebuffer(previous_framebuffer);
	glBindTexture(GL_TEXTURE_2D, previous_texture);

	static int scene_log_count = 0;
	if (scene_log_count < 4) {
		++scene_log_count;
		eDebug("[gEGLDC] %s framebuffer active %dx%d logical=%dx%d texture=%u framebuffer=%u",
			label, width, height, m_width, m_height, texture, framebuffer);
	}
	return true;
}

bool gEGLDC::ensureSceneFramebuffer() {
	if (!sceneFramebufferWanted() || m_width <= 0 || m_height <= 0) {
		deleteSceneFramebuffer();
		return false;
	}
	if (m_scene_framebuffer_unavailable)
		return false;

	const int target_width = sceneFramebufferWidth();
	const int target_height = sceneFramebufferHeight();
	if (target_width <= 0 || target_height <= 0)
		return false;

	if ((m_scene_frame_width && m_scene_frame_width != target_width) || (m_scene_frame_height && m_scene_frame_height != target_height))
		deleteSceneFramebuffer();

	if (!ensureSceneFramebufferObject(m_scene_frame_texture, m_scene_framebuffer, m_scene_frame_valid, target_width, target_height, "scene")) {
		m_scene_framebuffer_unavailable = true;
		return false;
	}

	m_scene_frame_width = target_width;
	m_scene_frame_height = target_height;
	return true;
}

void gEGLDC::deleteSceneFramebuffer() {
	completeAnimation(m_event_animation.completion);
	m_animation_deadline = 0;
	deleteCompactTextures();
	m_event_animation.effect.reset();
	m_event_animation.selection = nullptr;
	m_selection.reset();
	m_scene_viewport_set = false;
	if (!m_scene_framebuffer && !m_scene_frame_texture && !m_scene_spare_frame_texture) {
		m_scene_frame_width = 0;
		m_scene_frame_height = 0;
		m_scene_frame_valid = false;
		m_scene_animation_old_texture = 0;
		m_scene_animation_old_valid = false;
		return;
	}

	if (isInitialized()) {
		if (m_bound_framebuffer && m_bound_framebuffer == m_scene_framebuffer)
			bindFramebuffer(0);
		if (m_scene_framebuffer)
			glDeleteFramebuffers(1, &m_scene_framebuffer);
		if (m_scene_frame_texture)
			glDeleteTextures(1, &m_scene_frame_texture);
		if (m_scene_spare_frame_texture)
			glDeleteTextures(1, &m_scene_spare_frame_texture);
	} else {
		m_scene_framebuffer = 0;
		m_scene_frame_texture = 0;
		m_scene_spare_frame_texture = 0;
	}

	m_scene_framebuffer = 0;
	m_scene_frame_texture = 0;
	m_scene_spare_frame_texture = 0;
	m_scene_frame_width = 0;
	m_scene_frame_height = 0;
	m_scene_frame_valid = false;
	m_scene_animation_old_texture = 0;
	m_scene_animation_old_valid = false;
}

bool gEGLDC::bindSceneFramebuffer() {
	if (!ensureSceneFramebuffer())
		return false;

#ifdef GEGLDC_CHECK_STATE
	checkTrackedState();
#endif
	if (m_bound_framebuffer != m_scene_framebuffer)
		bindFramebuffer(m_scene_framebuffer);
	if (!m_scene_viewport_set) {
		glViewport(0, 0, m_scene_frame_width, m_scene_frame_height);
		m_scene_viewport_set = true;
	}
	return true;
}

void gEGLDC::clearSceneFramebuffer() {
	if (!bindSceneFramebuffer())
		return;

	glDisable(GL_BLEND);
	glDisable(GL_SCISSOR_TEST);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
	glClear(GL_COLOR_BUFFER_BIT);
	m_scene_frame_valid = true;
}

bool gEGLDC::presentSceneFramebuffer() {
	if (!sceneFramebufferActive())
		return false;

#ifdef DREAMNEXTGEN
	if (!m_fb_output.active())
		return false;
	{
		// Waiting for the page to leave the screen is what a blocking swap would do.
		e2eglScopedTimer wait_timer(m_frame_stats.swap_us);
		if (!m_fb_output.waitBackPage())
			return false;
	}
	e2eglScopedTimer timer(m_frame_stats.copy_us);
	const eRect dst = osdDestinationSurface();
	const bool fullscreen = dst.x() == 0 && dst.y() == 0 && dst.width() == surfaceWidth() && dst.height() == surfaceHeight();
	bindWindowFramebuffer();
	glDisable(GL_SCISSOR_TEST);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	if (!fullscreen || !m_scene_frame_valid) {
		glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
		glClear(GL_COLOR_BUFFER_BIT);
	}
	if (m_scene_frame_valid) {
		// The scene is stored bottom-up like a window surface, the page top-down as scanned out.
		const bool scaled = dst.width() != m_scene_frame_width || dst.height() != m_scene_frame_height;
		glBindFramebuffer(GL_READ_FRAMEBUFFER, m_scene_framebuffer);
		glBlitFramebuffer(0, 0, m_scene_frame_width, m_scene_frame_height, dst.x(), dst.y() + dst.height(), dst.x() + dst.width(), dst.y(),
			GL_COLOR_BUFFER_BIT, scaled ? GL_LINEAR : GL_NEAREST);
		++m_frame_stats.frame_copy_draws;
		m_frame_stats.frame_copy_pixels += rectPixels(dst);
		bindWindowFramebuffer();
	}
	return true;
#else
	bindWindowFramebuffer();
	glDisable(GL_SCISSOR_TEST);
	glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
	glClear(GL_COLOR_BUFFER_BIT);
	if (m_scene_frame_valid) {
		const eRect full_frame(0, 0, m_width, m_height);
		drawSceneCopy(full_frame);
	}
	glDisable(GL_BLEND);
#ifdef HAVE_DREAMBCM_EGL
#ifdef HWDM7252S
	// VC5 displays a buffer only after its render fence, so submitting is enough;
	// waiting here would keep the CPU from preparing the next frame.
	glFlush();
#else
	// The old Broadcom driver can expose an unfinished render-to-texture frame.
	glFinish();
#endif
#endif
	return true;
#endif
}

void gEGLDC::drawSceneCopy(const eRect& full_frame) {
	const eRect dst = osdDestinationSurface();
	if (dst.width() == m_scene_frame_width && dst.height() == m_scene_frame_height) {
		e2eglScopedTimer timer(m_frame_stats.copy_us);
		glDisable(GL_BLEND);
		if (m_texture_shader.drawFrameCopy(m_scene_frame_texture, dst.x(), surfaceHeight() - (dst.y() + dst.height()))) {
			++m_frame_stats.frame_copy_draws;
			m_frame_stats.frame_copy_pixels += rectPixels(dst);
			return;
		}
	}
	drawCopiedFrameTexture(m_scene_frame_texture, full_frame, full_frame, 1.0f, false);
}

bool gEGLDC::beginSceneFramebufferAnimation() {
	if (!sceneFramebufferActive() || m_scene_animation_old_valid || !m_scene_frame_valid)
		return false;

	flushTextBatch();
	// Copy the old picture out and keep drawing into the scene. Drawing on into
	// a copy would add the copy's rounding to the scene with every animation.
	if (!bindSceneFramebuffer() || !captureSceneTexture(m_scene_spare_frame_texture, eRect(0, 0, m_width, m_height)))
		return false;

	m_scene_animation_old_texture = m_scene_spare_frame_texture;
	m_scene_animation_old_valid = true;

	static int scene_animation_log_count = 0;
	if (scene_animation_log_count < 4) {
		++scene_animation_log_count;
		eDebug("[gEGLDC] scene animation old=%u new=%u", m_scene_animation_old_texture, m_scene_frame_texture);
	}
	return true;
}

void gEGLDC::finishSceneFramebufferAnimation() {
	m_scene_animation_old_texture = 0;
	m_scene_animation_old_valid = false;
	if (sceneFramebufferActive())
		bindSceneFramebuffer();
}

bool gEGLDC::swapWindowFramebuffer() {
	// Errors from calls without their own check, so they do not reach the next frame's checks.
	gles::takeErrors("frame");
	const unsigned long long swap_start_us = e2eglNowUs();
#ifdef DREAMNEXTGEN
	if (!m_fb_output.present(m_fb))
		return false;
#else
	if (!eglSwapBuffers(m_egl_display, m_egl_surface)) {
		eDebug("[gEGLDC] eglSwapBuffers failed. EGL error: 0x%x", eglGetError());
		return false;
	}
#endif

	const unsigned long long swap_end_us = e2eglNowUs();
	if (m_vsync_source)
		m_vsync_source->presented(swap_start_us, swap_end_us);
	m_frame_stats.swap_us += swap_end_us - swap_start_us;
	if (m_flip_count < 8) {
		++m_flip_count;
		eDebug("[gEGLDC] swap #%d at %dx%d logical=%dx%d", m_flip_count, surfaceWidth(), surfaceHeight(), m_width, m_height);
	}
	return true;
}

bool gEGLDC::ensureFrameTexture(GLuint& texture) {
	const bool capture_surface = !sceneFramebufferActive() && currentFramebufferUsesSurface();
	const bool capture_scaled_scene = sceneFramebufferActive() && sceneFramebufferUsesSurfaceScale();
	const int capture_width = sceneFramebufferActive() ? m_scene_frame_width : (capture_surface ? surfaceWidth() : m_width);
	const int capture_height = sceneFramebufferActive() ? m_scene_frame_height : (capture_surface ? surfaceHeight() : m_height);
	if (capture_width <= 0 || capture_height <= 0)
		return false;

	if (m_frame_texture_width != capture_width || m_frame_texture_height != capture_height ||
		m_frame_texture_surface != capture_surface || m_frame_texture_scene_scaled != capture_scaled_scene)
		deleteFrameTextures();

	if (!texture) {
		glGenTextures(1, &texture);
		glBindTexture(GL_TEXTURE_2D, texture);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, capture_width, capture_height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
		glBindTexture(GL_TEXTURE_2D, 0);
	}

	m_frame_texture_width = capture_width;
	m_frame_texture_height = capture_height;
	m_frame_texture_surface = capture_surface;
	m_frame_texture_scene_scaled = capture_scaled_scene;
	return texture != 0;
}

bool gEGLDC::copyCurrentFrameToTexture(GLuint& texture) {
	if (!ensureFrameTexture(texture))
		return false;

	const GLuint previous_framebuffer = m_bound_framebuffer;
	if (sceneFramebufferActive())
		bindFramebuffer(m_scene_framebuffer);

	gles::takeErrors("before frame copy");
	glBindTexture(GL_TEXTURE_2D, texture);
	glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, m_frame_texture_width, m_frame_texture_height);
	glBindTexture(GL_TEXTURE_2D, 0);
	if (sceneFramebufferActive())
		bindFramebuffer(previous_framebuffer);
	static int frame_capture_log_count = 0;
	if (frame_capture_log_count < 4) {
		++frame_capture_log_count;
		eDebug("[gEGLDC] captured frame texture %dx%d logical=%dx%d", m_frame_texture_width, m_frame_texture_height, m_width, m_height);
	}
	return gles::takeErrors("frame copy") == GL_NO_ERROR;
}

void gEGLDC::markFullFrame() {
	m_last_frame_valid = true;
	// Keep the original crop across repeated OSD moves.
	m_last_frame_osd = m_frame_texture_surface ? osdDestinationSurface()
		: eRect(0, 0, m_frame_texture_width, m_frame_texture_height);
}

void gEGLDC::captureCurrentFrameAsLast() {
	flushTextBatch();
	const unsigned long long start_us = e2eglNowUs();
	m_last_frame_presented = false;
	m_last_frame_valid = false;
	if (copyCurrentFrameToTexture(m_last_frame_texture)) {
		markFullFrame();
		++m_frame_stats.frame_captures;
	}
	m_frame_stats.capture_us += e2eglNowUs() - start_us;
}

void gEGLDC::capturePresentedFrame() {
	captureCurrentFrameAsLast();
	m_last_frame_presented = m_last_frame_valid;
}

void gEGLDC::restoreFrameIfNeeded() {
	if (!m_frame_restore_pending)
		return;

	const unsigned long long start_us = e2eglNowUs();
	m_frame_restore_pending = false;
	if (sceneFramebufferActive())
		return;
	if (m_preserved_swap || !m_last_frame_valid || !m_last_frame_texture)
		return;

	const eRect full_frame(0, 0, m_width, m_height);
	static int restore_log_count = 0;
	if (restore_log_count < 4) {
		++restore_log_count;
		eDebug("[gEGLDC] restoring previous frame after non-preserved swap");
	}
	glDisable(GL_SCISSOR_TEST);
	drawCopiedFrameTexture(m_last_frame_texture, full_frame, full_frame, 1.0f, false);
	glDisable(GL_BLEND);
	m_frame_stats.restore_us += e2eglNowUs() - start_us;
	++m_frame_stats.frame_restores;
}

void gEGLDC::copiedTextureSize(GLuint texture, int& width, int& height) const {
	width = m_width;
	height = m_height;
	if (texture == m_last_frame_texture || texture == m_animation_frame_texture) {
		width = m_frame_texture_width;
		height = m_frame_texture_height;
		return;
	}
	if (texture == m_scene_frame_texture || texture == m_scene_spare_frame_texture || texture == m_scene_animation_old_texture) {
		width = m_scene_frame_width ? m_scene_frame_width : m_width;
		height = m_scene_frame_height ? m_scene_frame_height : m_height;
	}
}

// Copies an area to the same place, texel for texel where possible: the interpolated mediump
// coordinates of drawCopiedFrameTexture blend in some of the next line on Mali.
void gEGLDC::copyFrameArea(GLuint texture, const eRect& area) {
	// A captured surface already has the OSD in its place.
	const bool surface = m_frame_texture_surface && (texture == m_last_frame_texture || texture == m_animation_frame_texture);
	const eRect dst = surface ? eRect(0, 0, surfaceWidth(), surfaceHeight()) : osdDestinationSurface();
	int width, height;
	copiedTextureSize(texture, width, height);
	if (texture && !area.empty() && !currentFramebufferIsScene() && dst.width() == width && dst.height() == height) {
		e2eglScopedTimer timer(m_frame_stats.copy_us);
		glDisable(GL_BLEND);
		glEnable(GL_SCISSOR_TEST);
		setGlScissor(area);
		const bool copied = m_top_down ? m_texture_shader.drawFrameCopy(texture, dst.x(), dst.y(), height)
									   : m_texture_shader.drawFrameCopy(texture, dst.x(), surfaceHeight() - dst.bottom());
		glDisable(GL_SCISSOR_TEST);
		if (copied) {
			++m_frame_stats.frame_copy_draws;
			m_frame_stats.frame_copy_pixels += rectPixels(area);
			return;
		}
	}
	drawCopiedFrameTexture(texture, area, area, 1.0f, false);
}

void gEGLDC::drawCopiedFrameTexture(GLuint texture, const eRect& dest, const eRect& source, float alpha, bool blend, const gRoundedClip* clip, const gGradientFill* fill, const gWindowCorners& corners) {
	e2eglScopedTimer timer(m_frame_stats.copy_us);
	if (!texture || dest.empty() || source.empty())
		return;

	int texture_width = m_width;
	int texture_height = m_height;
	copiedTextureSize(texture, texture_width, texture_height);
	if (texture_width <= 0 || texture_height <= 0)
		return;

	const bool texture_is_frame_capture = texture == m_last_frame_texture || texture == m_animation_frame_texture;
	const bool texture_is_surface = texture_is_frame_capture && m_frame_texture_surface;
	const bool texture_is_scene = texture == m_scene_frame_texture || texture == m_scene_spare_frame_texture ||
		texture == m_scene_animation_old_texture || (texture_is_frame_capture && m_frame_texture_scene_scaled);
	const eRect texture_source = texture_is_scene ? logicalToSceneRect(source) : (texture_is_surface ? logicalToSurfaceRect(source) : source);
	const int source_left = texture_source.left();
	const int source_right = texture_source.right();
	const int source_top = texture_source.top();
	const int source_bottom = texture_source.bottom();

	const float u0 = (float)source_left / (float)texture_width;
	const float u1 = (float)source_right / (float)texture_width;
	const float v0 = 1.0f - ((float)source_top / (float)texture_height);
	const float v1 = 1.0f - ((float)source_bottom / (float)texture_height);

	if (blend) {
		glEnable(GL_BLEND);
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	} else {
		glDisable(GL_BLEND);
	}

	if (!clip || !m_texture_shader.drawClippedCopy(dest, texture, u0, v0, u1, v1, *clip, fill))
		drawWindowTexture(texture, dest, source, clampFloat(alpha, 0.0f, 1.0f), corners, u0, v0, u1, v1);
	++m_frame_stats.frame_copy_draws;
	m_frame_stats.frame_copy_pixels += rectPixels(dest);
}

// The corners are cut in the window's own pixels: they stretch and move with its picture.
void gEGLDC::drawWindowTexture(GLuint texture, const eRect& dest, const eRect& source, float alpha, const gWindowCorners& corners, float u0, float v0, float u1, float v1) {
	const float scale_x = (float)source.width() / dest.width();
	const float scale_y = (float)source.height() / dest.height();
	const eRect& window = corners.window;
	m_texture_shader.drawTexture(dest.x(), dest.y(), dest.width(), dest.height(), texture, alpha, corners.radius, corners.edges, u0, v0, u1, v1, gTextureShader::alphaTestOff, false,
		dest.x() + (window.x() - source.x()) / scale_x, dest.y() + (window.y() - source.y()) / scale_y, window.width(), window.height(), false, 0, 1.0f, false, false, scale_x, scale_y);
}

void gEGLDC::drawStripedWindowTexture(GLuint texture, const eRect& source, float visible_progress, const gWindowCorners& corners) {
	const int strips = 8;
	const int strip_width = std::max(1, source.width() / strips);

	for (int i = 0; i < strips; ++i) {
		const int left = source.left() + i * strip_width;
		const int right = (i == strips - 1) ? source.right() : std::min(source.right(), left + strip_width);
		if (left >= right)
			continue;

		const float local = clampFloat((visible_progress * (strips + 2) - i) / 2.0f, 0.0f, 1.0f);
		if (local <= 0.0f)
			continue;

		eRect strip_source(left, source.top(), right - left, source.height());
		eRect strip_dest = strip_source;
		const int offset = (int)((1.0f - local) * source.height() * 0.18f);
		strip_dest.moveBy(0, (i & 1) ? offset : -offset);
		drawCopiedFrameTexture(texture, strip_dest, strip_source, local, true, nullptr, nullptr, corners);
	}
}

eRect gEGLDC::stripedWindowDamageRect(const eRect& source) const {
	const int overscan = std::max(1, (int)((float)source.height() * 0.18f) + 2);
	return clampToScreen(eRect(source.left(), source.top() - overscan, source.width(), source.height() + overscan * 2));
}

eRect gEGLDC::animatedWindowDestRect(const eRect& source, float visible_progress, bool show, int animation, float* alpha_out) const {
	(void)show;

	float x = (float)source.x();
	float y = (float)source.y();
	float w = (float)source.width();
	float h = (float)source.height();
	float alpha = visible_progress;
	float scale_x = 1.0f;
	float scale_y = 1.0f;
	float anchor_x = 0.5f;
	float anchor_y = 0.5f;
	const float hidden = 1.0f - visible_progress;
	const float screen_w = std::max(1.0f, (float)m_width);
	const float screen_h = std::max(1.0f, (float)m_height);
	const float width_ratio = w / screen_w;
	const float height_ratio = h / screen_h;
	const bool small_dialog = width_ratio < 0.68f && height_ratio < 0.68f;
	const bool large_window = width_ratio > 0.82f && height_ratio > 0.72f;
	const bool bottom_panel = source.bottom() > (int)(screen_h * 0.78f) && height_ratio < 0.42f;
	const bool top_panel = source.top() < (int)(screen_h * 0.18f) && height_ratio < 0.34f;
	const bool left_panel = source.left() < (int)(screen_w * 0.12f) && width_ratio < 0.76f && height_ratio > 0.42f;
	const bool right_panel = source.right() > (int)(screen_w * 0.88f) && width_ratio < 0.76f && height_ratio > 0.42f;

	gWindowAnimationParams params;
	params.x = x;
	params.y = y;
	params.w = w;
	params.h = h;
	params.alpha = visible_progress;
	params.scale_x = scale_x;
	params.scale_y = scale_y;
	params.anchor_x = anchor_x;
	params.anchor_y = anchor_y;
	params.progress = visible_progress;
	params.hidden = hidden;
	params.source = &source;
	params.screen_w = screen_w;
	params.screen_h = screen_h;
	params.small_dialog = small_dialog;
	params.large_window = large_window;
	params.bottom_panel = bottom_panel;
	params.top_panel = top_panel;
	params.left_panel = left_panel;
	params.right_panel = right_panel;

	const gWindowAnimationPreset& preset = windowAnimationPreset(animation);
	if (preset.apply)
		preset.apply(params);

	x = params.x;
	y = params.y;
	w = params.w;
	h = params.h;
	alpha = params.alpha;
	scale_x = params.scale_x;
	scale_y = params.scale_y;
	anchor_x = params.anchor_x;
	anchor_y = params.anchor_y;

	if (scale_x != 1.0f) {
		const float new_w = w * scale_x;
		x += (w - new_w) * anchor_x;
		w = new_w;
	}
	if (scale_y != 1.0f) {
		const float new_h = h * scale_y;
		y += (h - new_h) * anchor_y;
		h = new_h;
	}

	if (alpha_out)
		*alpha_out = alpha;
	return eRect((int)x, (int)y, std::max(1, (int)w), std::max(1, (int)h));
}

void gEGLDC::drawAnimatedWindowTexture(GLuint texture, const eRect& source, float visible_progress, bool show, int animation, const gWindowCorners& corners) {
	if (windowAnimationIsStriped(animation)) {
		drawStripedWindowTexture(texture, source, visible_progress, corners);
		return;
	}

	float alpha = visible_progress;
	eRect dest = animatedWindowDestRect(source, visible_progress, show, animation, &alpha);
	drawCopiedFrameTexture(texture, dest, source, alpha, true, nullptr, nullptr, corners);
}

void gEGLDC::deleteCompactTextures()
{
	m_discard_compact = false;
	if (eglGetCurrentContext() == m_egl_context && m_egl_context != EGL_NO_CONTEXT) {
		if (m_compactOld) glDeleteTextures(1, &m_compactOld);
		if (m_compactNew) glDeleteTextures(1, &m_compactNew);
	}
	m_compactOld = m_compactNew = 0;
}

bool gEGLDC::captureSceneTexture(GLuint& texture, const eRect& source)
{
	if (!sceneFramebufferActive() || !m_scene_frame_valid)
		return false;
	flushFillBatch();
	flushTextBatch();
	const eRect rect = logicalToSceneRect(source);
	if (rect.empty())
		return false;

	// Attribute errors to the capture, including its framebuffer bind.
	gles::takeErrors("before scene capture");
	bindFramebuffer(m_scene_framebuffer);
	const bool existing = texture != 0;
	if (!existing) glGenTextures(1, &texture);
	glBindTexture(GL_TEXTURE_2D, texture);
	if (existing) {
		glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, rect.x(), m_scene_frame_height - rect.bottom(), rect.width(), rect.height());
	} else {
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, rect.x(), m_scene_frame_height - rect.bottom(), rect.width(), rect.height(), 0);
	}
	glBindTexture(GL_TEXTURE_2D, 0);
	if (gles::takeErrors("scene capture") != GL_NO_ERROR) {
		glDeleteTextures(1, &texture);
		texture = 0;
		return false;
	}
	++m_frame_stats.frame_copy_draws;
	m_frame_stats.frame_copy_pixels += rectPixels(rect);
	return true;
}

void gEGLDC::drawCompactTexture(GLuint texture, const eRect& dest, const eRect& source, float alpha, bool blend, const gWindowCorners& corners)
{
	if (blend) {
		glEnable(GL_BLEND);
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	} else {
		glDisable(GL_BLEND);
	}
	drawWindowTexture(texture, dest, source, alpha, corners, 0, 1, 1, 0);
	++m_frame_stats.frame_copy_draws;
	m_frame_stats.frame_copy_pixels += rectPixels(dest);
}

void gEGLDC::queueWindowAnimation(const gAnimationSpec& spec) {
	gAnimationCompletionGuard completionGuard(spec.completion);
	const gAnimationWindowSpec& window = spec.window;
	const bool explicitStyle = window.style >= 0;
	// InfoBar show/hide also toggles companion windows before the same repaint.
	// Their generic effects must not replace the user's explicit InfoBar effect.
	if (m_pending_window_animation.active && m_pending_window_animation.explicitStyle && !explicitStyle)
		return;
	eRect rect = clampToScreen(window.rect);
	const int animation = window.style < 0 ? effectiveWindowAnimationForRect(rect, m_width, m_height) :
		clampInt(window.style, 0, E2EGL_WINDOW_ANIMATION_MAX);
	if (animation > 0 && !rect.empty()) {
		if (m_compactOld && m_pending_window_animation.rect != rect) {
			deleteCompactTextures();
			completeAnimation(m_pending_window_animation.completion);
			m_pending_window_animation.active = false;
		}
		bool compactReady = m_compactOld != 0;
#ifndef SYNC_PAINT
		if (!compactReady && !m_pending_window_animation.active && !m_scene_animation_old_valid && explicitStyle &&
			s_egl_animation_event && windowAnimationIsCompact(animation) &&
			rectPixels(rect) * 2 < (unsigned long long)m_width * m_height)
			compactReady = captureSceneTexture(m_compactOld, rect);
#endif
		const bool scene_animation_ready = !compactReady && (m_scene_animation_old_valid || beginSceneFramebufferAnimation());
		if (!compactReady && !scene_animation_ready)
			captureCurrentFrameAsLast();
		if (compactReady || scene_animation_ready || m_last_frame_valid) {
			if (m_pending_window_animation.completion)
				m_pending_window_animation.completion->done = true;
			m_pending_window_animation.completion = spec.completion;
			completionGuard.transfer();
			// A window animation preempts the pending selection; its token still completes.
			m_selection.dropPending();
			m_pending_window_animation.active = true;
			m_pending_window_animation.show = window.show;
			m_pending_window_animation.rect = rect;
			m_pending_window_animation.style = animation;
			m_pending_window_animation.durationMs = window.durationMs;
			m_pending_window_animation.explicitStyle = explicitStyle;
			m_pending_window_animation.corners = {window.rect, window.radius, window.radiusEdges};
			if (e2eglTraceGlEnabled())
				eDebug("[e2egl:animation] pending style=%d explicit=%d show=%d rect=%d,%d %dx%d", animation, explicitStyle, window.show, rect.x(), rect.y(), rect.width(), rect.height());
		}
	}
}

bool gEGLDC::runPendingWindowAnimation() {
	if (!m_pending_window_animation.active)
		return false;

	gAnimationToken completion = m_pending_window_animation.completion;
	m_pending_window_animation.completion.reset();
	gAnimationCompletionGuard completionGuard(completion);
	completeAnimation(m_pending_window_animation.completion);
	m_pending_window_animation.active = false;
	if (m_compactOld) {
		const PendingWindowAnimation& pending = m_pending_window_animation;
		if (captureSceneTexture(m_compactNew, pending.rect)) {
#ifdef HAVE_DREAMBCM_EGL
			glFinish();
#endif
			const int duration = pending.durationMs > 0 ? clampInt(pending.durationMs, 60, 1500) : windowAnimationDurationMs(pending.rect, m_width, m_height);
			// Retire an unused full-scene spare instead of retaining it beside the small layers.
			if (m_scene_spare_frame_texture) glDeleteTextures(1, &m_scene_spare_frame_texture);
			m_scene_spare_frame_texture = 0;
			eDebug("[e2egl:compact-animation] snapshot_bytes=%llu full_scene_bytes=%llu rect=%d,%d %dx%d",
				rectPixels(logicalToSceneRect(pending.rect)) * 8ULL, (unsigned long long)m_scene_frame_width * m_scene_frame_height * 4ULL,
				pending.rect.x(), pending.rect.y(), pending.rect.width(), pending.rect.height());
			auto effect = std::make_shared<CompactWindowEffect>();
			effect->source = pending.rect;
			effect->show = pending.show;
			effect->style = pending.style;
			effect->corners = pending.corners;
			if (startEventAnimation(m_compactOld, m_compactNew, true, pending.rect, pending.show, duration, effect, pending.style, true, completion)) {
				completionGuard.transfer();
				return true;
			}
		}
		deleteCompactTextures();
		bindSceneFramebuffer();
		return false;
	}

	const bool use_scene_frames = m_scene_animation_old_valid && sceneFramebufferActive();
	if (!m_last_frame_valid && !use_scene_frames) {
		if (use_scene_frames)
			finishSceneFramebufferAnimation();
		return false;
	}

	const eRect source = clampToScreen(m_pending_window_animation.rect);
	if (source.empty()) {
		if (use_scene_frames)
			finishSceneFramebufferAnimation();
		return false;
	}
	const int animation = m_pending_window_animation.style;
	if (animation <= 0) {
		if (use_scene_frames)
			finishSceneFramebufferAnimation();
		return false;
	}

	GLuint old_frame = 0;
	GLuint new_frame = 0;
	if (use_scene_frames) {
		old_frame = m_scene_animation_old_texture;
		new_frame = m_scene_frame_texture;
	} else {
		const unsigned long long animation_capture_start_us = e2eglNowUs();
		if (!copyCurrentFrameToTexture(m_animation_frame_texture)) {
			const unsigned long long animation_capture_us = e2eglNowUs() - animation_capture_start_us;
			m_frame_stats.capture_us += animation_capture_us;
			m_frame_stats.draw_us += animation_capture_us;
			return false;
		}
		const unsigned long long animation_capture_us = e2eglNowUs() - animation_capture_start_us;
		m_frame_stats.capture_us += animation_capture_us;
		m_frame_stats.draw_us += animation_capture_us;
		old_frame = m_last_frame_texture;
		new_frame = m_animation_frame_texture;
	}

	if (!old_frame || !new_frame) {
		if (use_scene_frames)
			finishSceneFramebufferAnimation();
		return false;
	}

	const unsigned long long animation_start_us = e2eglNowUs();
	unsigned long long source_sync_us = 0;
#ifdef HAVE_DREAMBCM_EGL
	if (use_scene_frames) {
		const unsigned long long sync_start_us = e2eglNowUs();
		// DreamBCM must finish both render-to-texture scenes before they are sampled by the animation.
		glFinish();
		source_sync_us = e2eglNowUs() - sync_start_us;
	}
#endif

	const bool show = m_pending_window_animation.show;
	const eRect full_frame(0, 0, m_width, m_height);
	const int duration_ms = m_pending_window_animation.durationMs > 0 ? clampInt(m_pending_window_animation.durationMs, 60, 1500) : windowAnimationDurationMs(source, m_width, m_height);
	auto effect = std::make_shared<WindowEffect>();
	effect->source = source;
	effect->show = show;
	effect->style = animation;
	effect->corners = m_pending_window_animation.corners;
	if (startEventAnimation(old_frame, new_frame, use_scene_frames, source, show, duration_ms, effect, animation, false, completion)) {
		completionGuard.transfer();
		return true;
	}
	const bool damage_only = !use_scene_frames && m_preserved_swap && e2eglAnimationDamageEnabled();
	eRect previous_damage = source;
	if (e2eglTraceGlEnabled())
		eDebug("[e2egl:animation] start type=%d show=%d rect=%d,%d %dx%d duration_ms=%d scene=%d source_sync_us=%llu",
			animation, show ? 1 : 0, source.x(), source.y(), source.width(), source.height(), duration_ms, use_scene_frames ? 1 : 0, source_sync_us);

	int frames = 0;
	{
		// The loop samples the captured frame; keep it from being overwritten.
		FrameCaptureHold captureHold(m_frame_capture_hold);
		for (float t = 0.0f;; t = animationProgress(animation_start_us, duration_ms)) {
			const unsigned long long animation_draw_start_us = e2eglNowUs();
			const float progress = gAnimationEase(effect->easing(), t);
			const float visible_progress = show ? progress : (1.0f - progress);

			if (use_scene_frames)
				bindAnimationFramebuffer();
			glDisable(GL_SCISSOR_TEST);
			gAnimationFrame frame;
			frame.before = old_frame;
			frame.after = new_frame;
			frame.progress = progress;
			if (damage_only) {
				eRect damage = windowAnimationIsStriped(animation) ? stripedWindowDamageRect(source) : animatedWindowDestRect(source, visible_progress, show, animation);
				damage = clampToScreen((damage | source) | previous_damage);
				frame.damage = damage;
				// Empty damage means nothing to redraw here; the effect's
				// empty-damage path draws the full frame, so only call it when set.
				if (!damage.empty())
					effect->compose(*this, frame);
				previous_damage = damage;
			} else {
				{
					e2eglScopedTimer timer(m_frame_stats.clear_us);
					glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
					glClear(GL_COLOR_BUFFER_BIT);
				}
				++m_frame_stats.clear_ops;
				++m_frame_stats.clear_rects;
				m_frame_stats.clear_pixels += rectPixels(full_frame);
				effect->compose(*this, frame);
			}

			glDisable(GL_BLEND);
			m_frame_stats.draw_us += e2eglNowUs() - animation_draw_start_us;
			if (use_scene_frames) {
				if (presentAnimationFrame())
					logAndResetFrameStats();
			} else {
				flip();
			}
			++frames;
			if (t >= 1.0f)
				break;
			waitForNextAnimationFrame(animation_draw_start_us);
		}
	}

	const unsigned long long animation_final_draw_start_us = e2eglNowUs();
	if (use_scene_frames) {
		finishSceneFramebufferAnimation();
		m_frame_stats.draw_us += e2eglNowUs() - animation_final_draw_start_us;
		flip();
		if (e2eglTraceGlEnabled())
			eDebug("[e2egl:animation] end type=%d show=%d frames=%d elapsed_us=%llu", animation, show ? 1 : 0, frames, e2eglNowUs() - animation_start_us);
		return true;
	}

	glDisable(GL_SCISSOR_TEST);
	if (damage_only) {
		eRect final_damage = clampToScreen(previous_damage | source);
		drawCopiedFrameTexture(new_frame, final_damage, final_damage, 1.0f, false);
	} else {
		{
			e2eglScopedTimer timer(m_frame_stats.clear_us);
			glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
			glClear(GL_COLOR_BUFFER_BIT);
		}
		++m_frame_stats.clear_ops;
		++m_frame_stats.clear_rects;
		m_frame_stats.clear_pixels += rectPixels(full_frame);
		drawCopiedFrameTexture(new_frame, full_frame, full_frame, 1.0f, false);
	}
	glDisable(GL_BLEND);

	std::swap(m_last_frame_texture, m_animation_frame_texture);
	markFullFrame();
	m_frame_stats.draw_us += e2eglNowUs() - animation_final_draw_start_us;
	flip();
	if (e2eglTraceGlEnabled())
		eDebug("[e2egl:animation] end type=%d show=%d frames=%d elapsed_us=%llu", animation, show ? 1 : 0, frames, e2eglNowUs() - animation_start_us);
	return true;
}

bool gEGLDC::queueSelectionTransition(gAnimationSpec& spec) {
	gAnimationSelectionSpec& info = spec.selection;
	if (info.cancel) {
		// Only the sender's spec and gesture; other lists keep theirs.
		const bool pending = m_selection.hasPending();
		m_selection.dropPending(info.source);
		if (pending && !m_selection.hasPending() && !m_animation_deadline && m_scene_animation_old_valid)
			finishSceneFramebufferAnimation();
		if (m_animation_deadline && m_event_animation.is_selection &&
			gSelectionGesture::cancelEnds(info.source, m_event_animation.selection)) {
			if (e2eglTraceGlEnabled())
				eDebug("[e2egl:listbox] cancel by viewport move");
			finishEventAnimation(false);
		}
		return true;
	}

	// The surface is half painted: the list's move snaps this cycle.
	if (m_selection.interrupted())
		return false;
	bool retarget = m_animation_deadline && m_event_animation.is_selection && m_event_animation.selection;
	// Gestures are per list; without a scene FBO also per list position.
	if (retarget && (info.source != m_event_animation.selection->source() ||
		(selectionDamageGesture() &&
			!m_selection.covers(gSelectionGesture::boundsFor(info.bounds, clampToScreen(info.from | info.to), eRect(0, 0, m_width, m_height)))))) {
		finishEventAnimation(false);
		retarget = false;
	}
	if (retarget && (m_event_animation.scene || selectionDamageGesture()))
		m_selection.markRepaint();
	if (s_egl_animation_listbox && !m_pending_window_animation.active && (retarget || !m_scene_animation_old_valid)) {
		const eRect from = clampToScreen(info.from);
		const eRect to = clampToScreen(info.to);
		if (!from.empty() && !to.empty() && from.size() == to.size() && from.topLeft() != to.topLeft()) {
			const bool presented_ready = m_last_frame_valid && m_last_frame_presented;
			const bool scene_animation_ready = !retarget && beginSceneFramebufferAnimation();
			if (!retarget && !scene_animation_ready && !presented_ready)
				captureCurrentFrameAsLast();
			if (retarget || scene_animation_ready || m_last_frame_valid) {
				gSelectionSpec selection_spec;
				static_cast<gSelectionMove&>(selection_spec) = info;
				selection_spec.from = from;
				selection_spec.to = to;
				selection_spec.bar.color = info.backgroundColor;
				selection_spec.bar.gradient = std::move(info.gradientColors);
				selection_spec.bar.gradient_orientation = info.gradientOrientation;
				selection_spec.bar.gradient_alpha_blend = info.gradientAlphaBlend;
				selection_spec.bar.filled = info.filled;
				selection_spec.bar.base = info.baseColor;
				selection_spec.bar.radius = info.radius;
				selection_spec.bar.radius_edges = info.radiusEdges;
				selection_spec.bar.pixmap = info.selectionPixmap;
				// The newest state wins; the superseded selection still completes.
				m_selection.queue(std::move(selection_spec), spec.completion);
				return true;
			}
		}
	}
	return false;
}

void gEGLDC::queueAnimation(const gOpcode* op) {
	gAnimationSpec* spec = op->parm.animationSpec;
	if (!spec)
		return;
	if (spec->kind == gAnimationKind::Selection) {
		// The queued selection owns the token; a request it cannot run completes now.
		if (!queueSelectionTransition(*spec)) {
			gAnimationToken completion = spec->completion;
			completeAnimation(completion);
		}
	} else {
		queueWindowAnimation(*spec);
	}
	delete spec;
}

void gEGLDC::drawBar(const eRect& area, const gBarStyle& bar) {
	if (area.empty())
		return;

	if (bar.pixmap) {
		glEnable(GL_BLEND);
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		GLuint texture = m_texture_manager.getTexture(bar.pixmap);
		if (texture) {
			const eSize pixmap_size = bar.pixmap->size();
			const int width = std::min(area.width(), pixmap_size.width());
			const int height = std::min(area.height(), pixmap_size.height());
			const eRect dest(area.x() + (area.width() - width) / 2, area.y() + (area.height() - height) / 2, width, height);
			m_texture_manager.setTextureFiltering(texture, false);
			m_texture_shader.drawTexture(dest.x(), dest.y(), dest.width(), dest.height(), texture, 1.0f,
				0.0f, 0, 0.0f, 0.0f, (float)width / (float)pixmap_size.width(), (float)height / (float)pixmap_size.height(), false);
		}
	} else {
		// Like a selected row at rest: replace what is below, only alpha gradients blend.
		const auto draw = [&](const gRGB& color, const std::vector<gRGB>& gradient, bool replace) {
			m_advanced_shader.drawAdvancedRect(area.x(), area.y(), area.width(), area.height(), bar.radius,
				bar.radius_edges, gradient, bar.gradient_orientation, !replace, 0,
				colorAlpha(color), color, 0, gRGB(), replace);
		};
		const bool blend = !bar.gradient.empty() && bar.gradient_alpha_blend;
		// Below rounded rows the base shows in the smoothed edge.
		if (bar.filled && (blend || bar.radius > 0))
			draw(bar.base, {}, true);
		if (blend) {
			glEnable(GL_BLEND);
			glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		}
		draw(bar.color, bar.gradient, !blend);
	}

	glDisable(GL_BLEND);
}

// Draws a window in front of the listbox over the bar in area.
void gEGLDC::drawWindowCover(const gWindowCover& window, const eRect& area, const gBarStyle& bar) {
	const eRect visible = area & window.rect;
	if (visible.empty())
		return;

	glEnable(GL_BLEND);
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	if (window.picture) {
		const GLuint texture = m_texture_manager.getTexture(window.picture);
		if (texture) {
			const float width = window.rect.width(), height = window.rect.height();
			const eRect source(visible.topLeft() - window.rect.topLeft(), visible.size());
			m_texture_manager.setTextureFiltering(texture, false);
			// Cut to the bar's outline: next to it the frame already contains the window.
			m_texture_shader.drawTexture(visible.x(), visible.y(), visible.width(), visible.height(), texture, 1.0f, bar.pixmap ? 0 : bar.radius, bar.radius_edges,
				source.left() / width, source.top() / height, source.right() / width, source.bottom() / height, gTextureShader::alphaTestOff, false,
				area.x(), area.y(), area.width(), area.height());
		}
	} else {
		glEnable(GL_SCISSOR_TEST);
		setGlScissor(visible);
		m_advanced_shader.drawAdvancedRect(window.rect.x(), window.rect.y(), window.rect.width(), window.rect.height(), window.radius, window.radius_edges, window.gradient,
			window.gradient_orientation, true, 0, colorAlpha(window.color), window.color);
		glDisable(GL_SCISSOR_TEST);
	}
	glDisable(GL_BLEND);
}

bool gEGLDC::runPendingSelectionTransition() {
	gSelectionSpec spec;
	gAnimationToken completion;
	if (!m_selection.takePending(spec, completion))
		return false;
	// Early returns drop the spec; the guard completes its token.
	gAnimationCompletionGuard completionGuard(completion);
	spec.from = clampToScreen(spec.from);
	spec.to = clampToScreen(spec.to);
	const eRect from = spec.from;
	const eRect to = spec.to;
	if (!s_egl_animation_listbox || from.empty() || to.empty() ||
		from.size() != to.size() || from.topLeft() == to.topLeft()) {
		if (m_scene_animation_old_valid && sceneFramebufferActive())
			finishSceneFramebufferAnimation();
		return false;
	}

	if (m_animation_deadline && m_event_animation.is_selection && m_event_animation.selection) {
		if (m_event_animation.scene ? updateSelectionTarget(spec, completion) : updateSelectionDamageTarget(spec, completion)) {
			if (m_event_animation.scene)
				captureSelectionBefore("retarget", true);
			completionGuard.transfer();
			return true;
		}
		// No valid before-frame; the flush presents the target.
		finishEventAnimation(false);
		return false;
	}

	const bool use_scene_frames = m_scene_animation_old_valid && sceneFramebufferActive();
	if (!m_last_frame_valid && !use_scene_frames)
		return false;

	GLuint old_frame = 0;
	GLuint new_frame = 0;
	bool partial = false;
	if (use_scene_frames) {
		old_frame = m_last_frame_valid && m_last_frame_presented ? m_last_frame_texture : m_scene_animation_old_texture;
		new_frame = m_scene_frame_texture;
	} else {
		const unsigned long long capture_start_us = e2eglNowUs();
		// A damage gesture only composes inside the listbox.
		const eRect bounds = spec.bounds.empty() ? eRect() : clampToScreen(spec.bounds | from | to);
		partial = selectionDamageAllowed() && !bounds.empty();
		const bool captured = partial
			? copyFrameRectToTexture(m_animation_frame_texture, bounds)
			: copyCurrentFrameToTexture(m_animation_frame_texture);
		m_frame_stats.capture_us += e2eglNowUs() - capture_start_us;
		if (!captured)
			return false;
		// copyFrameRectToTexture counts its own capture.
		if (!partial)
			++m_frame_stats.frame_captures;
		old_frame = m_last_frame_texture;
		new_frame = m_animation_frame_texture;
	}
	if (!old_frame || !new_frame) {
		if (use_scene_frames)
			finishSceneFramebufferAnimation();
		return false;
	}

#ifdef HAVE_DREAMBCM_EGL
	if (use_scene_frames)
		glFinish();
#endif

	const unsigned long long animation_start_us = e2eglNowUs();
	const eRect full_frame(0, 0, m_width, m_height);
	auto animation = std::make_shared<gSelectionAnimation>(std::move(spec));
	const int duration_ms = gSelectionAnimation::durationMs(
		gSelectionAnimation::distance(from, to), gSelectionAnimation::span(from, to));
	m_selection.clearRepaint();
	if (startEventAnimation(old_frame, new_frame, use_scene_frames, to, true, duration_ms, animation, 0, false, completion)) {
		// A damage gesture's after-frame is already the next before-frame.
		if (use_scene_frames)
			captureSelectionBefore("start", true);
		completionGuard.transfer();
		return true;
	}
	const bool damage_only = !use_scene_frames && !sceneFramebufferActive() && m_preserved_swap && e2eglAnimationDamageEnabled();
	const eRect damage = damage_only ? clampToScreen(animation->damage()) : eRect();
	animation->startSync();
	if (e2eglTraceGlEnabled())
		eDebug("[e2egl:listbox] start from=%d,%d %dx%d to=%d,%d duration_ms=%d scene=%d damage=%d,%d %dx%d",
			from.x(), from.y(), from.width(), from.height(), to.x(), to.y(), duration_ms, use_scene_frames ? 1 : 0,
			damage.x(), damage.y(), damage.width(), damage.height());

	int frames = 0;
	{
		// The loop samples the captured frame; keep it from being overwritten.
		FrameCaptureHold captureHold(m_frame_capture_hold);
		for (float t = 0.0f;; t = animationProgress(animation_start_us, duration_ms)) {
			const unsigned long long draw_start_us = e2eglNowUs();
			const float progress = gAnimationEase(animation->easing(), t);

			if (use_scene_frames)
				bindAnimationFramebuffer();
			if (!damage.empty()) {
				// Scissor assumes the standard bottom-up viewport of the animation framebuffer.
				glEnable(GL_SCISSOR_TEST);
				setGlScissor(damage);
			} else {
				glDisable(GL_SCISSOR_TEST);
				glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
				glClear(GL_COLOR_BUFFER_BIT);
				++m_frame_stats.clear_ops;
				++m_frame_stats.clear_rects;
				m_frame_stats.clear_pixels += rectPixels(full_frame);
			}
			gAnimationFrame frame;
			frame.before = old_frame;
			frame.after = new_frame;
			frame.progress = progress;
			frame.damage = damage;
			animation->compose(*this, frame);
			if (!damage.empty())
				glDisable(GL_SCISSOR_TEST);
			glDisable(GL_BLEND);
			m_frame_stats.draw_us += e2eglNowUs() - draw_start_us;

			if (use_scene_frames) {
				if (presentAnimationFrame())
					logAndResetFrameStats();
			} else
				flip();
			++frames;
			if (t >= 1.0f)
				break;
			waitForNextAnimationFrame(draw_start_us);
		}
	}

	const unsigned long long final_draw_start_us = e2eglNowUs();
	if (use_scene_frames) {
		finishSceneFramebufferAnimation();
		m_frame_stats.draw_us += e2eglNowUs() - final_draw_start_us;
		flip();
	} else {
		glDisable(GL_SCISSOR_TEST);
		if (!damage.empty()) {
			drawCopiedFrameTexture(new_frame, damage, damage, 1.0f, false);
		} else {
			glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
			glClear(GL_COLOR_BUFFER_BIT);
			drawCopiedFrameTexture(new_frame, full_frame, full_frame, 1.0f, false);
		}
		glDisable(GL_BLEND);
		std::swap(m_last_frame_texture, m_animation_frame_texture);
		// A list-only capture cannot serve full-frame restores.
		if (partial) {
			m_last_frame_valid = false;
			m_last_frame_presented = false;
		} else
			markFullFrame();
		m_frame_stats.draw_us += e2eglNowUs() - final_draw_start_us;
		flip();
	}

	if (e2eglTraceGlEnabled())
		eDebug("[e2egl:listbox] end frames=%d elapsed_us=%llu damage=%d,%d %dx%d", frames, e2eglNowUs() - animation_start_us,
			damage.x(), damage.y(), damage.width(), damage.height());
	return true;
}

bool gEGLDC::updateSelectionTarget(gSelectionSpec& next, gAnimationToken completion) {
	if (!m_event_animation.scene || !m_event_animation.selection || !sceneFramebufferActive())
		return false;
	if (!m_selection.beforeReady())
		return false;

	completeAnimation(m_event_animation.completion);
	m_event_animation.completion = completion;
	m_event_animation.source = next.to;
	// oldFrame: scene at the previous spec flush; newFrame: live scene.
	m_event_animation.oldFrame = m_selection.takeBefore();
	m_event_animation.newFrame = m_scene_frame_texture;
	m_selection.clearRepaint();
	m_event_animation.selection->retarget(next, e2eglNowUs());
	presentEventUpdate();
	return true;
}

void gEGLDC::captureSelectionBefore(const char* reason, bool flush) {
	if (!m_event_animation.selection)
		return;
	// Capture into the slot not holding the before-frame; allocated on first use.
	GLuint* target = &m_animation_frame_texture;
	if (m_event_animation.oldFrame == m_animation_frame_texture)
		target = &m_last_frame_texture;
	const bool last = target == &m_last_frame_texture;
	if (copyCurrentFrameToTexture(*target)) {
		if (!m_event_animation.selection)
			return;
		if (last) {
			markFullFrame();
			m_last_frame_presented = false;
		}
		m_selection.setBefore(*target);
		if (e2eglTraceGlEnabled())
			eDebug("[e2egl:listbox] capture reason=%s target=%s texture=%u flush=%d",
				reason, last ? "last" : "animation", *target, flush ? 1 : 0);
	} else {
		if (last)
			m_last_frame_valid = m_last_frame_presented = false;
		m_selection.clearBefore();
		if (e2eglTraceGlEnabled())
			eDebug("[e2egl:listbox] capture failed reason=%s flush=%d", reason, flush ? 1 : 0);
	}
}

// No scene FBO, preserved swap: frames compose only the gesture's damage.
bool gEGLDC::selectionDamageAllowed() const {
#ifdef SYNC_PAINT
	return false;
#else
	return s_egl_animation_event && s_egl_animation_listbox && m_preserved_swap &&
		!sceneFramebufferActive() && e2eglAnimationDamageEnabled();
#endif
}

bool gEGLDC::selectionDamageGesture() const {
	return m_animation_deadline && m_event_animation.selection && !m_event_animation.scene;
}

// The list clips its own draws to its rect. A draw that overlaps the list and
// reaches past it is another window (popup, repaint behind a closing one):
// the before-frame and the bar would cover it.
bool gEGLDC::selectionCoveredBy(const eRect& bounds, const gRegion& clip) const {
	const eRect list = clampToScreen(bounds);
	// Not the clip's bounding box: widgets on both sides of the list span it.
	return !list.empty() && std::any_of(clip.rects.begin(), clip.rects.end(), [&list, &clip](const eRect& rect) {
		if (!rect.intersects(list))
			return false;
		if ((rect & list) != rect)
			return true;
		// Regions are cut into bands: a draw across the top or bottom edge can
		// be two rectangles that meet there.
		return std::any_of(clip.rects.begin(), clip.rects.end(), [&list, &rect](const eRect& other) {
			return other.left() < rect.right() && rect.left() < other.right() &&
				((rect.top() == list.top() && other.bottom() == list.top()) ||
				 (rect.bottom() == list.bottom() && other.top() == list.bottom()));
		});
	});
}

GLuint* gEGLDC::frameTextureSlot(GLuint texture) {
	if (texture && texture == m_animation_frame_texture)
		return &m_animation_frame_texture;
	if (texture && texture == m_last_frame_texture)
		return &m_last_frame_texture;
	return nullptr;
}

// Partial copy; the rest of the texture is kept.
bool gEGLDC::copyFrameRectToTexture(GLuint& texture, const eRect& rect) {
	// After a partial write, even a failed one, the slot is no full frame.
	if (&texture == &m_last_frame_texture) {
		m_last_frame_valid = false;
		m_last_frame_presented = false;
	}
	if (rect.empty())
		return true;
	flushFillBatch();
	flushTextBatch();
	if (!ensureFrameTexture(texture))
		return false;

	const bool scene = sceneFramebufferActive();
	eRect source = rect;
	int framebuffer_height = m_height;
	if (scene) {
		source = logicalToSceneRect(rect);
		framebuffer_height = m_scene_frame_height;
	} else if (m_frame_texture_surface) {
		source = logicalToSurfaceRect(rect);
		framebuffer_height = surfaceHeight();
	}
	source &= eRect(0, 0, m_frame_texture_width, m_frame_texture_height);
	if (source.empty())
		return true;

	const GLuint previous_framebuffer = m_bound_framebuffer;
	if (scene)
		bindFramebuffer(m_scene_framebuffer);
	gles::takeErrors("before frame rect copy");
	const int y = framebuffer_height - source.bottom();
	glBindTexture(GL_TEXTURE_2D, texture);
	glCopyTexSubImage2D(GL_TEXTURE_2D, 0, source.x(), y, source.x(), y, source.width(), source.height());
	glBindTexture(GL_TEXTURE_2D, 0);
	if (scene)
		bindFramebuffer(previous_framebuffer);
	if (gles::takeErrors("frame rect copy") != GL_NO_ERROR)
		return false;
	++m_frame_stats.frame_captures;
	return true;
}

// Restores the damage from the bar-less after-frame, once per paint cycle.
void gEGLDC::eraseSelectionBar() {
	if (selectionDamageGesture())
		restoreSelectionDamage(m_selection.takeErase(m_event_animation.newFrame));
}

void gEGLDC::restoreSelectionDamage(const gSelectionGesture::BarRestore& restore) {
	if (!restore.texture)
		return;
	flushFillBatch();
	flushTextBatch();
	bindWindowFramebuffer();
	glDisable(GL_SCISSOR_TEST);
	drawCopiedFrameTexture(restore.texture, restore.damage, restore.damage, 1.0f, false);
	glDisable(GL_BLEND);
}

// The previous after-frame becomes the before-frame; the list is recaptured as after-frame.
bool gEGLDC::updateSelectionDamageTarget(gSelectionSpec& next, gAnimationToken completion) {
	if (!selectionDamageGesture() || sceneFramebufferActive())
		return false;
	// The frames only cover the gesture's list.
	if (!m_selection.covers(gSelectionGesture::boundsFor(next.bounds, next.from | next.to, eRect(0, 0, m_width, m_height))))
		return false;
	// Keep the bar out of the copy.
	eraseSelectionBar();

	GLuint* target = m_event_animation.newFrame == m_animation_frame_texture ? &m_last_frame_texture : &m_animation_frame_texture;
	if (!copyFrameRectToTexture(*target, m_selection.bounds()) || !selectionDamageGesture())
		return false;

	completeAnimation(m_event_animation.completion);
	m_event_animation.completion = completion;
	m_event_animation.source = next.to;
	m_event_animation.oldFrame = m_event_animation.newFrame;
	m_event_animation.newFrame = *target;
	m_selection.addDamage(clampToScreen(next.from | next.to));
	m_selection.clearRepaint();
	if (e2eglTraceGlEnabled())
		eDebug("[e2egl:listbox] capture reason=retarget-damage target=%s rect=%d,%d %dx%d damage=%d,%d %dx%d",
			target == &m_last_frame_texture ? "last" : "animation",
			m_selection.bounds().x(), m_selection.bounds().y(), m_selection.bounds().width(), m_selection.bounds().height(),
			m_selection.damage().x(), m_selection.damage().y(), m_selection.damage().width(), m_selection.damage().height());
	m_event_animation.selection->retarget(next, e2eglNowUs());
	presentEventUpdate();
	return true;
}

bool gEGLDC::startEventAnimation(GLuint oldFrame, GLuint newFrame, bool scene, const eRect& source, bool show, int durationMs, std::shared_ptr<gAnimationEffect> effect, int style, bool compact, gAnimationToken completion)
{
#ifdef SYNC_PAINT
	return false;
#else
	if (!s_egl_animation_event)
		return false;
	if (!scene && !(effect && effect->isSelection() && selectionDamageAllowed()))
		return false;
	// Finishing here could delete the frames passed in; exec() prevents overlap.
	if (m_animation_deadline) {
		eDebug("[e2egl:event-animation] unexpected overlapping start");
		return false;
	}
	m_event_animation.completion = completion;
	m_event_animation.frames = 0;
	m_event_animation.workMaxUs = 0;
	// Read per gesture: the video mode and the setting can change between gestures.
	if (m_vsync_source && m_vsync.setPeriod(s_egl_animation_vsync ? m_vsync_source->periodUs() : 0))
		m_vsync_source->reset();
	m_event_animation.effect = std::move(effect);
	m_event_animation.is_selection = m_event_animation.effect && m_event_animation.effect->isSelection();
	m_event_animation.compact = compact;
	m_event_animation.scene = scene;
	m_event_animation.show = show;
	m_event_animation.oldFrame = oldFrame;
	m_event_animation.newFrame = newFrame;
	m_event_animation.source = source;
	m_event_animation.started = e2eglNowUs();
	m_event_animation.durationMs = durationMs;
	m_event_animation.style = style;
	m_event_animation.first_seen_us = 0;
	m_event_animation.queued_opcodes = 0;
	m_event_animation.queued_draws = 0;
	m_event_animation.selection = dynamic_cast<gSelectionAnimation*>(m_event_animation.effect.get());
	if (m_event_animation.selection)
		m_event_animation.selection->start(m_event_animation.started);
	m_selection.resetDamage();
	if (!scene && m_event_animation.selection) {
		// The old slot predates this move; force an OSD recapture even on abort.
		m_last_frame_valid = false;
		const eRect move = m_event_animation.selection->from() | m_event_animation.selection->to();
		m_selection.beginDamage(
			gSelectionGesture::boundsFor(m_event_animation.selection->bounds(), move, eRect(0, 0, m_width, m_height)),
			clampToScreen(move));
	}
	// Gesture frames skip the capture; the next start needs a fresh one.
	if (m_event_animation.selection)
		m_last_frame_presented = false;
	m_animation_deadline = m_event_animation.started;
	if (m_event_animation.selection)
		eDebug("[e2egl:event-animation] start selection=1 velocity=%.3f wrapped=%d interval_ms=%.1f press_us=%llu prev_us=%llu scene=%d style=%d show=%d rect=%d,%d %dx%d",
			m_event_animation.selection->velocity(),
			m_event_animation.selection->wrapped() ? 1 : 0,
			m_event_animation.selection->intervalMs(),
			m_event_animation.selection->pressUs(), m_event_animation.selection->previousPressUs(),
			scene, style, show, source.x(), source.y(), source.width(), source.height());
	else
		eDebug("[e2egl:event-animation] start selection=%d duration_ms=%d scene=%d style=%d show=%d rect=%d,%d %dx%d", m_event_animation.is_selection, durationMs, scene, style, show, source.x(), source.y(), source.width(), source.height());
	renderEventFrame();
	return true;
#endif
}

void gEGLDC::finishEventAnimation(bool present)
{
	// The bar of a damage gesture is in the surface.
	if (selectionDamageGesture() && eglGetCurrentContext() == m_egl_context && m_egl_context != EGL_NO_CONTEXT)
		eraseSelectionBar();
	if (!m_animation_deadline.exchange(0))
		return;
	const EventAnimation animation = m_event_animation;
	gAnimationCompletionGuard completionGuard(animation.completion);
	m_event_animation.completion.reset();
	m_event_animation.effect.reset();
	m_event_animation.selection = nullptr;
	m_selection.reset();
	if (animation.compact)
		deleteCompactTextures();
	finishSceneFramebufferAnimation();
	if (present)
		flip();
	const unsigned long long elapsed_us = e2eglNowUs() - animation.started;
	if (e2eglTraceGlEnabled())
		eDebug("[e2egl:event-animation] end selection=%d frames=%d elapsed_us=%llu interrupted=%d queued_opcodes=%d queued_draws=%d first_seen_us=%llu",
			animation.is_selection, animation.frames, elapsed_us, !present,
			animation.queued_opcodes, animation.queued_draws,
			animation.first_seen_us ? animation.first_seen_us - animation.started : 0);
	else
		eDebug("[e2egl:event-animation] end selection=%d frames=%d elapsed_us=%llu interrupted=%d",
			animation.is_selection, animation.frames, elapsed_us, !present);
}

void gEGLDC::abortEventAnimation()
{
	if (!m_animation_deadline.exchange(0))
		return;
	const EventAnimation animation = m_event_animation;
	gAnimationCompletionGuard completionGuard(animation.completion);
	m_event_animation.completion.reset();
	m_event_animation.effect.reset();
	m_event_animation.selection = nullptr;
	// No context: defer the GL restore, release gesture and token now.
	if (!animation.scene && animation.selection)
		m_deferred_restore = m_selection.takeErase(animation.newFrame);
	m_discard_compact = animation.compact;
	m_selection.reset();
	m_scene_animation_old_texture = 0;
	m_scene_animation_old_valid = false;
	m_last_frame_presented = false;
	m_frame_restore_pending = !m_preserved_swap && !animation.scene;
	const unsigned long long elapsed_us = e2eglNowUs() - animation.started;
	if (e2eglTraceGlEnabled())
		eDebug("[e2egl:event-animation] aborted selection=%d frames=%d elapsed_us=%llu queued_opcodes=%d queued_draws=%d first_seen_us=%llu",
			animation.is_selection, animation.frames, elapsed_us,
			animation.queued_opcodes, animation.queued_draws,
			animation.first_seen_us ? animation.first_seen_us - animation.started : 0);
	else
		eDebug("[e2egl:event-animation] aborted selection=%d frames=%d elapsed_us=%llu",
			animation.is_selection, animation.frames, elapsed_us);
}

// Retarget, captures and token handoff have already happened. With vsync
// pacing the frame at the pending deadline shows them, so a burst of updates
// within one period costs one frame; otherwise present now.
void gEGLDC::presentEventUpdate() {
	const unsigned long long due = m_animation_deadline.load();
	if (!due)
		return;
	const unsigned long long now = e2eglNowUs();
	if (m_vsync.period()) {
		if (due > now)
			return;
	} else if (m_event_animation.selection)
		m_animation_deadline = now;
	renderEventFrame();
}

bool gEGLDC::canStepAnimationBetweenOpcodes() const
{
	if (eventAnimationCanStep())
		return true;
	// Not before the retry is due: gRC would spin on a paused gesture.
	const unsigned long long retry_us = m_osd_retry_us.load();
	return retry_us && retry_us <= e2eglNowUs();
}

void gEGLDC::renderAnimationFrame()
{
	std::lock_guard<std::recursive_mutex> lock(m_egl_mutex);
	endTextureTarget();
	const unsigned long long retry_us = m_osd_retry_us.load();
	if (retry_us) {
		// Restore under the old viewport before the next frame. gRC may wake for
		// the retry alone, so keep the gesture's deadline and repaint pause.
		const unsigned long long now = e2eglNowUs();
		if (retry_us <= now)
			applyPendingOSDPosition();
		const unsigned long long due = m_animation_deadline.load();
		if (!due || due > now || !eventAnimationCanStep())
			return;
	}
	renderEventFrame();
}

void gEGLDC::renderEventFrame()
{
	std::lock_guard<std::recursive_mutex> lock(m_egl_mutex);
	endTextureTarget();
	if (!m_animation_deadline)
		return;
	if (m_graphics_suspended || !isInitialized() || !makeCurrent()) {
		eDebug("[e2egl:event-animation] abort selection=%d suspended=%d initialized=%d",
			m_event_animation.is_selection, m_graphics_suspended ? 1 : 0, isInitialized() ? 1 : 0);
		abortEventAnimation();
		return;
	}
	const unsigned long long started = e2eglNowUs();
	m_vsync.frameStarted(m_animation_deadline, started);
	EventAnimation& animation = m_event_animation;
	// Velocity model: done when the bar reaches the target, not on progress.
	if (animation.selection && animation.selection->reached()) {
		finishEventAnimation(true);
		return;
	}
	float progress = 0.0f;
	if (animation.selection) {
		animation.selection->advance(started);
	} else {
		progress = animationProgress(animation.started, animation.durationMs);
		if (progress >= 1.0f) {
			finishEventAnimation(true);
			return;
		}
		progress = gAnimationEase(animation.effect ? animation.effect->easing() : gAnimationEasingLinear, progress);
	}
	const eRect fullFrame(0, 0, m_width, m_height);
	const bool damage_frame = !animation.scene && animation.selection;
	if (damage_frame) {
		bindWindowFramebuffer();
		glEnable(GL_SCISSOR_TEST);
		setGlScissor(m_selection.damage());
	} else {
		bindAnimationFramebuffer();
		glDisable(GL_SCISSOR_TEST);
		glClearColor(0, 0, 0, 0);
		glClear(GL_COLOR_BUFFER_BIT);
		++m_frame_stats.clear_ops;
		++m_frame_stats.clear_rects;
		m_frame_stats.clear_pixels += rectPixels(fullFrame);
	}
	if (animation.effect) {
		gAnimationFrame frame;
		frame.before = animation.oldFrame;
		frame.after = animation.newFrame;
		frame.progress = progress;
		if (damage_frame)
			frame.damage = m_selection.damage();
		animation.effect->compose(*this, frame);
	}
	if (damage_frame)
		glDisable(GL_SCISSOR_TEST);
	glDisable(GL_BLEND);
	const unsigned int draw_us = (unsigned int)(e2eglNowUs() - started);
	m_frame_stats.draw_us += draw_us;
	if (damage_frame ? swapWindowFramebuffer() : presentAnimationFrame())
		logAndResetFrameStats();
	++animation.frames;
	m_animation_deadline = eventFrameDeadline(started, draw_us, (unsigned int)(e2eglNowUs() - started));
}

// Late states are skipped by time-based progress, so a frame never waits for a missed one.
unsigned long long gEGLDC::eventFrameDeadline(unsigned long long started, unsigned int drawUs, unsigned int presentedUs) {
	EventAnimation& animation = m_event_animation;
	if (m_vsync.period()) {
		if (const unsigned long long vsync = m_vsync_source->lastVsyncUs())
			m_vsync.observe(vsync);
		animation.workMaxUs = std::max(animation.workMaxUs, m_vsync_source->presentInLead() ? presentedUs : drawUs);
		if (const unsigned long long deadline = m_vsync.nextStart(e2eglNowUs(), started, animation.workMaxUs, m_vsync_source->presentInLead()))
			return deadline;
	}
	if (animation.selection)
		return started + (unsigned long long)(animation.selection->nextFrameDelayMs() * 1000.0f);
	return started + 16000ULL;
}

eRect gEGLDC::currentSpinnerRect() const {
	if (m_nativeSpinner)
		return m_nativeSpinnerRect;
	return m_width >= 1920 ? m_spinner_pos_FHD : m_spinner_pos_HD;
}

gPixmap* gEGLDC::currentSpinnerBackground() const {
	if (m_nativeSpinner)
		return m_nativeSpinnerSaved;
	return m_width >= 1920 ? m_spinner_saved_FHD : m_spinner_saved_HD;
}

void gEGLDC::updateNativeSpinnerGeometry() {
	const eSize screen(m_width, m_height);
	if (screen == m_nativeSpinnerScreen)
		return;

	// Same geometry as gDC::drawNativeSpinner().
	const int diameter = std::min(std::min(screen.width(), screen.height()), std::max(8, (32 * screen.height() + 360) / 720));
	const int x = std::max(0, std::min(screen.width() - diameter, m_nativeSpinnerPosition.x() * screen.width() / 1280));
	const int y = std::max(0, std::min(screen.height() - diameter, m_nativeSpinnerPosition.y() * screen.height() / 720));
	const eSize spinner_size(diameter, diameter);
	m_nativeSpinnerRect = eRect(ePoint(x, y), spinner_size);
	m_nativeSpinnerFrame = new gPixmap(spinner_size, 32, gPixmap::accelNever);
	m_nativeSpinnerSaved = new gPixmap(spinner_size, 32, gPixmap::accelNever);
	m_spinnerRenderer.resize(diameter);
	m_nativeSpinnerScreen = screen;
	m_nativeSpinnerVisible = false;
	invalidateSpinnerBackground();
}

void gEGLDC::drawNativeSpinnerFrame(const eRect& rect) {
	if (!m_nativeSpinnerFrame || !m_nativeSpinnerFrame->surface || !m_nativeSpinnerFrame->surface->data)
		return;

	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	const uint64_t milliseconds = uint64_t(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
	if (!m_nativeSpinnerVisible) {
		m_nativeSpinnerStart = milliseconds;
		m_nativeSpinnerVisible = true;
	}

	gUnmanagedSurface* surface = m_nativeSpinnerFrame->surface;
	m_texture_manager.prepareSurface(surface);
	if (surface->gl_texture_id) {
		m_texture_manager.queueForDeletion(surface->gl_texture_id);
		surface->gl_texture_id = 0;
	}
	m_spinnerRenderer.render(surface->data, surface->stride, milliseconds - m_nativeSpinnerStart, m_spinnerColor.load(std::memory_order_relaxed));
	surface->cpu_content_valid = true;
	surface->gl_content_valid = false;
	drawPixmap(m_nativeSpinnerFrame, rect, gPixmap::blitAlphaBlend);
}

void gEGLDC::invalidateSpinnerBackground(bool clear_pending) {
	m_spinner_background_valid = false;
	m_spinner_background_width = 0;
	m_spinner_background_height = 0;
	m_spinner_background_clear = false;
	if (clear_pending)
		m_spinner_clear_pending = true;
}

void gEGLDC::clearSpinnerRect(const eRect& rect) {
	const eRect area = clampToScreen(rect);
	if (area.empty())
		return;

	flushFillBatchIfOverlaps(area);
	glDisable(GL_BLEND);
	glEnable(GL_SCISSOR_TEST);
	setGlScissor(area);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
	glClear(GL_COLOR_BUFFER_BIT);
	glDisable(GL_SCISSOR_TEST);
}

bool gEGLDC::clearSpinnerBackgroundPixmap(gPixmap* background) {
	if (!background || !background->surface || !background->surface->data || background->surface->bpp != 32)
		return false;

	gUnmanagedSurface* surface = background->surface;
	m_texture_manager.prepareSurface(surface);
	const int width = std::min(std::max(0, surface->x), background->size().width());
	const int height = std::min(std::max(0, surface->y), background->size().height());
	if (width <= 0 || height <= 0 || surface->stride < width * 4)
		return false;

	if (surface->gl_texture_id) {
		m_texture_manager.queueForDeletion(surface->gl_texture_id);
		surface->gl_texture_id = 0;
	}
	if (surface->gl_framebuffer_id) {
		m_texture_manager.queueFramebufferForDeletion(surface->gl_framebuffer_id);
		surface->gl_framebuffer_id = 0;
	}

	for (int y = 0; y < height; ++y)
		memset((uint8_t*)surface->data + y * surface->stride, 0, width * 4);
	surface->cpu_content_valid = true;
	surface->gl_content_valid = false;
	return true;
}

bool gEGLDC::captureSpinnerBackground() {
	gPixmap* background = currentSpinnerBackground();
	const eRect rect = clampToScreen(currentSpinnerRect());
	if (!background || !background->surface || rect.empty())
		return false;

	bool ok = false;
	const bool clear_background = m_spinner_clear_pending;
	bool cleared_background = false;
	if (clear_background) {
		ok = clearSpinnerBackgroundPixmap(background);
		cleared_background = ok;
	}
	if (!ok) {
		ok = readFramebufferRegion(rect, background);
		cleared_background = false;
	}
	m_spinner_clear_pending = false;
	m_spinner_background_valid = ok;
	m_spinner_background_width = ok ? m_width : 0;
	m_spinner_background_height = ok ? m_height : 0;
	m_spinner_background_clear = ok && cleared_background;
	return ok;
}

void gEGLDC::enableSpinner() {
	flushTextBatch();
	if (m_nativeSpinner) {
		if (m_width < 8 || m_height < 8)
			return;
		updateNativeSpinnerGeometry();
		m_nativeSpinnerVisible = false;
	}
	// A new spinner must capture the current OSD, including redraws since the last surface reset.
	m_spinner_clear_pending = false;
	captureSpinnerBackground();
	incrementSpinner();
}

void gEGLDC::disableSpinner() {
	flushTextBatch();
	const eRect rect = currentSpinnerRect();
	if (m_spinner_clear_pending) {
		clearSpinnerRect(rect);
		m_spinner_clear_pending = false;
	} else if (m_spinner_background_valid && m_spinner_background_width == m_width && m_spinner_background_height == m_height) {
		if (m_spinner_background_clear)
			clearSpinnerRect(rect);
		else
			drawPixmap(currentSpinnerBackground(), rect, 0);
	}
	m_nativeSpinnerVisible = false;
	invalidateSpinnerBackground();
}

void gEGLDC::incrementSpinner() {
	flushTextBatch();
	if (m_nativeSpinner) {
		if (m_width < 8 || m_height < 8)
			return;
		updateNativeSpinnerGeometry();
	} else if (!m_spinner_pic || !m_spinner_num)
		return;

	if (!m_spinner_background_valid || m_spinner_background_width != m_width || m_spinner_background_height != m_height)
		captureSpinnerBackground();

	const eRect rect = currentSpinnerRect();
	if (m_spinner_background_valid) {
		if (m_spinner_background_clear)
			clearSpinnerRect(rect);
		else
			drawPixmap(currentSpinnerBackground(), rect, 0);
	}
	if (m_nativeSpinner) {
		drawNativeSpinnerFrame(rect);
		return;
	}
	if (m_spinner_pic[m_spinner_i])
		drawPixmap(m_spinner_pic[m_spinner_i], rect, gPixmap::blitAlphaBlend);

	m_spinner_i++;
	m_spinner_i %= m_spinner_num;
}

void gEGLDC::renderGlyph(const ePoint& pos, gPixmap* glyph_mask, const gRGB& color, const gRegion* textClip, uint64_t atlasKey) {
	if (!glyph_mask || !glyph_mask->surface || glyph_mask->surface->bpp != 8)
		return;

	const gRegion& clip = textClip ? *textClip : m_current_clip;
	const eRect glyph_bounds(pos.x(), pos.y(), glyph_mask->size().width(), glyph_mask->size().height());
	const eRect screen_bounds = drawBounds();
	if (clip.empty() || !glyph_bounds.intersects(clip.extends) || !glyph_bounds.intersects(screen_bounds))
		return;
	recoverFontAtlas();

	glyph_uv uv;
	// Glyph identity from the text layout; hash the pixels only without one.
	glyph_key_t key = atlasKey ? atlasKey : hashGlyphMask(glyph_mask);

	if (!m_font_atlas.getGlyph(key, uv)) {
		int w = glyph_mask->size().width();
		int h = glyph_mask->size().height();
		int pitch = glyph_mask->surface->stride;
		uint8_t* data = (uint8_t*)glyph_mask->surface->data;
		if (!m_font_atlas.addGlyph(key, w, h, pitch, data, uv, false)) {
			flushTextBatchForReason(textFlushAtlas);
			if (!m_font_atlas.addGlyph(key, w, h, pitch, data, uv, true))
				return;
		}
	}

	float r = colorComponent(color.r);
	float g = colorComponent(color.g);
	float b = colorComponent(color.b);
	float a = colorAlpha(color);

	const float u_span = uv.u1 - uv.u0;
	const float v_span = uv.v1 - uv.v0;
	unsigned int clipped_quads = 0;

	for (unsigned int i = 0; i < clip.rects.size(); ++i) {
		eRect clipped = glyph_bounds & clip.rects[i] & screen_bounds;
		if (clipped.empty())
			continue;

		const float x0 = clipped.left();
		const float y0 = clipped.top();
		const float x1 = clipped.right();
		const float y1 = clipped.bottom();
		const float u0 = uv.u0 + ((float)(clipped.left() - glyph_bounds.left()) / (float)uv.width) * u_span;
		const float v0 = uv.v0 + ((float)(clipped.top() - glyph_bounds.top()) / (float)uv.height) * v_span;
		const float u1 = uv.u0 + ((float)(clipped.right() - glyph_bounds.left()) / (float)uv.width) * u_span;
		const float v1 = uv.v0 + ((float)(clipped.bottom() - glyph_bounds.top()) / (float)uv.height) * v_span;

		float vertices[48] = {x0, y0, u0, v0, r, g, b, a, x0, y1, u0, v1, r, g, b, a, x1, y0, u1, v0, r, g, b, a,
							  x1, y0, u1, v0, r, g, b, a, x0, y1, u0, v1, r, g, b, a, x1, y1, u1, v1, r, g, b, a};

		m_text_batch_buffer.insert(m_text_batch_buffer.end(), vertices, vertices + 48);
		addTextBatchRect(clipped);
		if (m_text_batch_bounds_valid)
			m_text_batch_bounds |= clipped;
		else {
			m_text_batch_bounds = clipped;
			m_text_batch_bounds_valid = true;
		}
		++clipped_quads;
		if (m_text_batch_buffer.size() >= MAX_BATCH_GLYPHS * 48)
			flushTextBatchForReason(textFlushLimit);
	}

	if (clipped_quads) {
		++m_frame_stats.glyphs;
		m_frame_stats.text_draw_rects += clipped_quads;
	}
}

void gEGLDC::recoverFontAtlas()
{
	if (!m_fontAtlasRetrySmaller)
		return;
	// Never resize inside flushTextBatch(): renderGlyph may still hold UVs
	// for more clip rectangles of that glyph. Change the atlas before lookup.
	flushTextBatchForReason(textFlushAtlas);
	if (m_fontAtlasRetrySmaller) {
		m_fontAtlasRetrySmaller = false;
		m_font_atlas.reduceSize();
	}
}

void gEGLDC::logTextRenderFailure(const char* stage)
{
	++m_textRenderErrorCount;
	if (m_textRenderErrorCount > 8 && m_textRenderErrorCount % 64 != 0)
		return;
	gPixmap* atlas = m_font_atlas.getPixmap();
	GLint framebuffer = 0;
	GLint viewport[4] = {};
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
	glGetIntegerv(GL_VIEWPORT, viewport);
	eWarning("[gEGLDC] text render failure stage=%s count=%u atlas=%dx%d texture=%u dirty=%d quads=%zu osd=%dx%d framebuffer=%d viewport=%d,%d %dx%d",
		stage, m_textRenderErrorCount, atlas ? atlas->size().width() : 0, atlas ? atlas->size().height() : 0,
		atlas && atlas->surface ? atlas->surface->gl_texture_id : 0, m_font_atlas.isDirty(), m_text_batch_buffer.size() / 48,
		m_width, m_height, framebuffer, viewport[0], viewport[1], viewport[2], viewport[3]);
}

GLuint gEGLDC::prepareFontAtlasTexture()
{
	// Keep errors from earlier rendering separate from the atlas operation.
	gles::takeErrors("before atlas upload");
	glActiveTexture(GL_TEXTURE0);
#ifdef HAVE_GLES3
	if (gles::isGLES3())
		glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
#endif
	gPixmap* atlas_pix = m_font_atlas.getPixmap();
	if (atlas_pix && atlas_pix->surface)
		m_texture_manager.prepareSurface(atlas_pix->surface);
	const bool atlas_texture_valid = atlas_pix && atlas_pix->surface && atlas_pix->surface->gl_texture_id && atlas_pix->surface->gl_content_valid;
	GLuint tex_id = m_texture_manager.getTexture(atlas_pix);
	if (!tex_id) {
		// getTexture() reports the GL error; retain the CPU atlas and dirty state.
		logTextRenderFailure("allocate atlas (see gTextureManager)");
		m_fontAtlasRetrySmaller = atlas_pix && atlas_pix->size().width() > 512;
		return 0;
	}
	glBindTexture(GL_TEXTURE_2D, tex_id);
	if (!atlas_texture_valid)
		eDebug("[gEGLDC] font atlas uploaded size=%dx%d texture=%u bytes=%llu osd=%dx%d",
			atlas_pix->size().width(), atlas_pix->size().height(), tex_id,
			static_cast<unsigned long long>(atlas_pix->size().width()) * atlas_pix->size().height(), m_width, m_height);

	if (m_font_atlas.isDirty()) {
		if (!atlas_texture_valid) {
			m_font_atlas.clearDirty();
		} else {
			const std::vector<eRect>& dirty_rects = m_font_atlas.getDirtyRects();
			const eRect fallback_dirty = m_font_atlas.getDirtyRect();
			const int dirty_count = dirty_rects.empty() ? 1 : (int)dirty_rects.size();
			const int stride = atlas_pix->size().width();
			GLenum uploadError = GL_NO_ERROR;

			glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
			GLenum src_fmt = GL_LUMINANCE;
#ifdef HAVE_GLES3
			if (gles::isGLES3())
				src_fmt = GL_RED;
#endif
			for (int i = 0; i < dirty_count; ++i) {
				eRect dirty = dirty_rects.empty() ? fallback_dirty : dirty_rects[i];
				dirty &= eRect(ePoint(0, 0), atlas_pix->size());
				if (dirty.empty())
					continue;

				// GLES 2.0 cannot address sub-rect rows in client memory. GLES3 can upload
				// only the dirty atlas rectangle via GL_UNPACK_ROW_LENGTH.
				int start_x = 0;
				const int start_y = dirty.top();
				int upload_width = atlas_pix->size().width();
				const int height = dirty.height();
				const uint8_t* data = (const uint8_t*)atlas_pix->surface->data + start_y * stride;

#ifdef HAVE_GLES3
				if (gles::isGLES3()) {
					start_x = dirty.left();
					upload_width = dirty.width();
					data += start_x;
					glPixelStorei(GL_UNPACK_ROW_LENGTH, stride);
				}
#endif
				glTexSubImage2D(GL_TEXTURE_2D, 0, start_x, start_y, upload_width, height, src_fmt, GL_UNSIGNED_BYTE, data);
				uploadError = gles::takeErrors("atlas update");
				if (uploadError != GL_NO_ERROR)
					break;
				++m_frame_stats.font_uploads;
				m_frame_stats.font_upload_pixels += rectPixels(eRect(start_x, start_y, upload_width, height));
			}

#ifdef HAVE_GLES3
			if (gles::isGLES3())
				glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
#endif
			glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
			if (uploadError != GL_NO_ERROR) {
				gles::takeErrors("after atlas update failure");
				// Re-upload the CPU copy once, keeping all glyphs and UVs. Do not
				// mark a partial/failed update clean or keep using that texture.
				m_texture_manager.queueForDeletion(tex_id, atlas_pix->surface->gl_context_generation);
				atlas_pix->surface->gl_texture_id = 0;
				atlas_pix->surface->gl_content_valid = false;
				m_texture_manager.processDeletions();
				tex_id = m_texture_manager.getTexture(atlas_pix);
				if (!tex_id) {
					logTextRenderFailure("rebuild atlas (see gTextureManager)");
					m_fontAtlasRetrySmaller = atlas_pix->size().width() > 512;
					return 0;
				}
				glBindTexture(GL_TEXTURE_2D, tex_id);
				if (m_textRenderErrorCount <= 8 || m_textRenderErrorCount % 64 == 0)
					eWarning("[gEGLDC] font atlas recovered size=%dx%d texture=%u", atlas_pix->size().width(), atlas_pix->size().height(), tex_id);
			}
			m_font_atlas.clearDirty();
		}
	}
	m_fontAtlasRetrySmaller = false;
	return tex_id;
}

void gEGLDC::flushTextBatch() {
	flushFillBatch();
	if (m_text_batch_buffer.empty())
		return;
	e2eglScopedTimer timer(m_frame_stats.text_us);
	++m_frame_stats.text_batches;

	const GLuint tex_id = prepareFontAtlasTexture();
	if (tex_id) {
		glEnable(GL_BLEND);
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		glDisable(GL_SCISSOR_TEST);
		if (!m_text_shader.drawBatchChecked(m_text_batch_buffer.data(), m_text_batch_buffer.size()))
			logTextRenderFailure("draw text (see gTextShader)");
	}

	glDisable(GL_BLEND);

	m_text_batch_buffer.clear();
	m_text_batch_rects.clear();
	m_text_batch_bounds_valid = false;
}

void gEGLDC::exec(const gOpcode* opcode) {
	std::lock_guard<std::recursive_mutex> lock(m_egl_mutex);
	endTextureTarget();

	if (!m_render_thread_known) {
		m_render_thread = pthread_self();
		m_render_thread_known = true;
	}
	if (opcode->opcode == gOpcode::invoke) {
		if (isInitialized() && m_egl_display != EGL_NO_DISPLAY && m_egl_surface != EGL_NO_SURFACE)
			makeCurrent();
		// The callback can change a managed texture and re-enter the renderer.
		m_texture_manager.invalidateTextureFilters();
		(*opcode->parm.invoke)();
		m_texture_manager.invalidateTextureFilters();
		// It can also leave another framebuffer or viewport behind.
		if (m_egl_context != EGL_NO_CONTEXT && eglGetCurrentContext() == m_egl_context) {
			GLint framebuffer = 0;
			glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
			m_bound_framebuffer = framebuffer;
		}
		m_scene_viewport_set = false;
		return;
	}

	/*
	 * fbClass::lock() prevents new paint commands while an external GLES
	 * client is active. Commands which were already queued still have to be
	 * consumed so their parameter objects and references are released.
	 * Discard them without drawing while retaining correct ownership cleanup.
	 */
	if (m_graphics_suspended) {
		discardOpcode(opcode);
		return;
	}

	if (!isInitialized()) {
		discardOpcode(opcode);
		return;
	}

	if (opcodeCanRunWithoutEGLContext(opcode->opcode)) {
		const unsigned long long draw_start_us = e2eglNowUs();
		{
			e2eglScopedTimer timer(m_frame_stats.state_us);
			gDC::exec(opcode);
		}
		m_frame_stats.draw_us += e2eglNowUs() - draw_start_us;
		return;
	}

	if (m_surface_lost && m_egl_surface == EGL_NO_SURFACE && e2eglNowUs() - m_surface_retry_us > 500000ULL) {
		m_surface_retry_us = e2eglNowUs();
		eDebug("[gEGLDC] retrying lost EGL window surface at %dx%d logical=%dx%d", surfaceWidth(), surfaceHeight(), m_width, m_height);
		refresh();
	}

	if (!makeCurrent()) {
		discardOpcode(opcode);
		return;
	}

	const unsigned long long draw_start_us = e2eglNowUs();
	bool draw_time_recorded = false;
	{
		e2eglScopedTimer timer(m_frame_stats.texture_gc_us);
		m_texture_manager.processDeletions();
	}
	const bool draws_to_surface = opcodeDrawsToSurface(opcode->opcode);
	// Position/time updates repaint an already visible MediaInfoBar. Keep its
	// animation alive and update the final scene; new window transitions still cancel.
	const bool liveWindowAnimation = m_animation_deadline && m_event_animation.scene && !m_event_animation.is_selection &&
		windowAnimationIsLive(m_event_animation.style);
	// Trace-only: count opcodes and draws seen while the animation is live.
	if (e2eglTraceGlEnabled() && m_animation_deadline && opcode->opcode != gOpcode::flush && opcode->opcode != gOpcode::flip) {
		if (!m_event_animation.first_seen_us)
			m_event_animation.first_seen_us = e2eglNowUs();
		++m_event_animation.queued_opcodes;
		if (draws_to_surface)
			++m_event_animation.queued_draws;
	}
	const bool animation_start = opcode->opcode == gOpcode::startAnimation;
	const bool selection_spec = animation_start && opcode->parm.animationSpec &&
		opcode->parm.animationSpec->kind == gAnimationKind::Selection;
	const bool spinner = opcode->opcode == gOpcode::enableSpinner ||
		opcode->opcode == gOpcode::disableSpinner || opcode->opcode == gOpcode::incrementSpinner;
	if (!m_animation_deadline && draws_to_surface && !spinner && m_selection.hasPending() &&
		selectionCoveredBy(m_selection.pendingBounds(), m_current_clip)) {
		if (e2eglTraceGlEnabled())
			eDebug("[e2egl:listbox] cancel pending selection by draw over the list");
		m_selection.interruptCycle();
		if (m_scene_animation_old_valid && !m_pending_window_animation.active)
			finishSceneFramebufferAnimation();
	}
	if (m_animation_deadline && animation_start && !selection_spec) {
		// Before queueWindowAnimation captures, live windows included.
		finishEventAnimation(false);
	} else if (m_animation_deadline && ((draws_to_surface && !liveWindowAnimation) || selection_spec)) {
		if (draws_to_surface && !spinner && m_event_animation.is_selection && m_event_animation.selection &&
			selectionCoveredBy(m_event_animation.selection->bounds(), m_current_clip)) {
			if (e2eglTraceGlEnabled())
				eDebug("[e2egl:listbox] cancel by draw over the list");
			finishEventAnimation(false);
			m_selection.interruptCycle();
		} else if (m_event_animation.is_selection && m_event_animation.scene && m_event_animation.selection) {
			// Never read a half-painted scene. A before-frame the last flush missed
			// is captured here, at the first draw.
			if (draws_to_surface) {
				if (m_selection.needsBeforeCapture())
					captureSelectionBefore("first-draw-fallback", false);
				if (m_animation_deadline)
					m_selection.markRepaint();
			}
		} else if (selectionDamageGesture()) {
			if (draws_to_surface) {
				eraseSelectionBar();
				m_selection.noteDirty(spinner ? currentSpinnerRect() : m_current_clip.extends);
				m_selection.markRepaint();
			}
		} else {
			finishEventAnimation(false);
		}
	}
	const bool may_flush_to_surface = opcode->opcode == gOpcode::flush || opcode->opcode == gOpcode::flip || animation_start;
	bool using_scene_framebuffer = false;
	if (sceneFramebufferWanted() && (draws_to_surface || may_flush_to_surface))
		using_scene_framebuffer = bindSceneFramebuffer();
	if (draws_to_surface) {
		if (!using_scene_framebuffer)
			restoreFrameIfNeeded();
		else
			m_frame_restore_pending = false;
	}

	switch (opcode->opcode) {
		case gOpcode::flush:
		case gOpcode::flip:
			executeFlush(opcode, draw_start_us, liveWindowAnimation);
			draw_time_recorded = true;
			break;

		case gOpcode::startAnimation:
			flushTextBatch();
			queueAnimation(opcode);
			break;

		default:
			drawOpcode(opcode);
			break;
	}

	if (!draw_time_recorded)
		m_frame_stats.draw_us += e2eglNowUs() - draw_start_us;

	releaseCurrent();
}

// The draw time ends here: presenting is not part of it.
void gEGLDC::executeFlush(const gOpcode* opcode, unsigned long long drawStartUs, bool liveWindowAnimation) {
	flushTextBatch();
	m_frame_stats.draw_us += e2eglNowUs() - drawStartUs;
	if (liveWindowAnimation && m_animation_deadline) {
		presentLiveWindowUpdate();
	} else {
		presentFlush();
		m_selection.endCycle();
	}
	gDC::exec(opcode);
}

void gEGLDC::presentLiveWindowUpdate() {
	if (m_event_animation.compact && m_event_animation.show) {
		if (!captureSceneTexture(m_compactNew, m_event_animation.source))
			finishEventAnimation(true);
		else
			m_event_animation.newFrame = m_compactNew;
	}
	presentEventUpdate();
}

// Shows what a flush completed: a queued transition, the running event
// animation with this flush folded in, or the plain frame.
void gEGLDC::presentFlush() {
	// A window transition repaints the gesture's surface.
	if (m_pending_window_animation.active && selectionDamageGesture())
		finishEventAnimation(false);
	if (runPendingWindowAnimation() || runPendingSelectionTransition())
		return;
	if (m_animation_deadline && m_event_animation.selection && m_event_animation.scene) {
		// Present even an empty flush through the effect; a plain flip shows the final row.
		m_event_animation.newFrame = m_scene_frame_texture;
		m_selection.clearRepaint();
		presentEventUpdate();
	} else if (m_selection.repaintPending() && selectionDamageGesture()) {
		foldSelectionRepaint();
	} else if (m_vsync.period() && selectionDamageGesture()) {
		// A deferred update may have left the bar erased; a plain flip would show that.
		presentEventUpdate();
	} else {
		if (m_selection.repaintPending())
			finishEventAnimation(false);
		// Same invariant as flip(): a running animation owns m_last_frame_texture.
		if (!m_animation_deadline && !m_frame_capture_hold && !m_preserved_swap && !sceneFramebufferActive())
			capturePresentedFrame();
		flip();
	}
}

// Folds the repainted part of the list into the after-frame.
void gEGLDC::foldSelectionRepaint() {
	GLuint* after = frameTextureSlot(m_event_animation.newFrame);
	const eRect dirty = m_selection.dirty();
	if (!dirty.empty() && (!after || !copyFrameRectToTexture(*after, dirty) || !selectionDamageGesture())) {
		finishEventAnimation(false);
		flip();
		return;
	}
	if (e2eglTraceGlEnabled() && !dirty.empty())
		eDebug("[e2egl:listbox] capture reason=repaint rect=%d,%d %dx%d", dirty.x(), dirty.y(), dirty.width(), dirty.height());
	m_selection.clearRepaint();
	presentEventUpdate();
}

namespace {
// Widget snapshots: state opcodes stay on this DC, drawing runs on the GPU into the
// snapshot texture. Without a texture the snapshot is painted by the CPU instead.
class gEGLSnapshotDC : public gDC {
	ePtr<gEGLDC> m_egl;
	bool m_cpu = false;

public:
	gEGLSnapshotDC(gEGLDC* egl, gPixmap* image) : gDC(image), m_egl(egl) {}
	void exec(const gOpcode* opcode) override {
		if (m_cpu || opcodeCanRunWithoutEGLContext(opcode->opcode) || opcode->opcode == gOpcode::flush || opcode->opcode == gOpcode::flip) {
			gDC::exec(opcode);
			return;
		}
		switch (m_egl->drawToTexture(*this, opcode)) {
			case gEGLDC::TextureDraw::drawn:
				return;
			case gEGLDC::TextureDraw::lost:
				discardOpcode(opcode);
				return;
			case gEGLDC::TextureDraw::unavailable:
				m_cpu = true;
				gDC::exec(opcode);
				return;
		}
	}
};
} // namespace

ePtr<gDC> gEGLDC::createSnapshotDC(const eSize& size, ePtr<gPixmap>& image) {
	image = new gPixmap(size, 32, gPixmap::accelNever);
	return new gEGLSnapshotDC(this, image);
}

gEGLDC::TextureDraw gEGLDC::drawToTexture(gDC& dc, const gOpcode* opcode) {
	std::lock_guard<std::recursive_mutex> lock(m_egl_mutex);
	ePtr<gPixmap> image;
	dc.getPixmap(image);
	gUnmanagedSurface* surface = image ? image->surface : nullptr;
	const bool started = surface && surface->gl_framebuffer_id;
	if (!surface || surface != m_texture_target_surface || surface->gl_framebuffer_id != m_bound_framebuffer)
		endTextureTarget();
	if (m_graphics_suspended || !isInitialized() || !makeCurrent())
		return started ? TextureDraw::lost : TextureDraw::unavailable;
	if (!m_texture_target_surface) {
		if (!m_texture_manager.ensureRenderTexture(surface))
			return started ? TextureDraw::lost : TextureDraw::unavailable;
		beginTextureTarget(image);
	}
	swapDrawState(dc);
	drawOpcode(opcode);
	swapDrawState(dc);
	surface->gl_content_valid = true;
	surface->cpu_content_valid = false;
	return TextureDraw::drawn;
}

// Each render target switch submits the pending GPU job, so consecutive
// snapshot opcodes keep the texture bound until the next screen access.
void gEGLDC::beginTextureTarget(gPixmap* image) {
	gUnmanagedSurface* surface = image->surface;
	flushTextBatch();
	flushFillBatch();
	m_texture_target_previous_framebuffer = m_bound_framebuffer;
	glGetIntegerv(GL_VIEWPORT, m_texture_target_previous_viewport);
	bindFramebuffer(surface->gl_framebuffer_id);
	glViewport(0, 0, surface->x, surface->y);
	m_texture_target = eSize(surface->x, surface->y);
	m_texture_target_surface = surface;
	m_texture_target_image = image;
	m_basic_shader.setFramebufferResolution((float)surface->x, (float)surface->y);
	m_advanced_shader.setFramebufferResolution((float)surface->x, (float)surface->y);
	m_texture_shader.setFramebufferResolution((float)surface->x, (float)surface->y);
	m_text_shader.setFramebufferResolution((float)surface->x, (float)surface->y);
}

void gEGLDC::endTextureTarget() {
	if (!m_texture_target_surface)
		return;
	flushTextBatch();
	flushFillBatch();
	m_basic_shader.setResolution((float)m_width, (float)m_height);
	m_advanced_shader.setResolution((float)m_width, (float)m_height);
	m_texture_shader.setResolution((float)m_width, (float)m_height);
	m_text_shader.setResolution((float)m_width, (float)m_height);
	m_texture_target = eSize();
	m_texture_target_surface = nullptr;
	bindFramebuffer(m_texture_target_previous_framebuffer);
	const GLint* v = m_texture_target_previous_viewport;
	glViewport(v[0], v[1], v[2], v[3]);
	m_texture_target_image = nullptr;
}

// Without a current context nothing can be flushed or rebound.
void gEGLDC::dropTextureTarget() {
	if (!m_texture_target_surface)
		return;
	m_text_batch_buffer.clear();
	m_text_batch_rects.clear();
	m_text_batch_bounds_valid = false;
	m_fill_batch_buffer.clear();
	m_fill_batch_bounds = eRect::emptyRect();
	m_fill_batch_valid = false;
	m_texture_target = eSize();
	m_texture_target_surface = nullptr;
	m_texture_target_image = nullptr;
}

// Draws one opcode into the bound framebuffer. Animation and scene
// bookkeeping stays in exec(); texture targets call this directly.
void gEGLDC::drawOpcode(const gOpcode* opcode) {
	switch (opcode->opcode) {
		case gOpcode::fill:
		{
			eRect area = opcode->parm.fill->area;
			area.moveBy(m_current_offset);
			m_draw_clip.intersect(m_current_clip, area);
			flushTextBatchIfOverlaps(m_draw_clip, textFlushFill);
			drawRegion(m_draw_clip, m_foreground_color_rgb);
			delete opcode->parm.fill;
			break;
		}

		case gOpcode::fillRegion:
			{
				gRegion region = opcode->parm.fillRegion->region;
				region.moveBy(m_current_offset);
				flushTextBatchIfOverlaps(m_current_clip & region, textFlushFill);
			}
			executeFillRegion(opcode);
			delete opcode->parm.fillRegion;
			break;

		case gOpcode::rectangle:
		{
			eRect area = opcode->parm.rectangle->area;
			area.moveBy(m_current_offset);
			m_draw_clip.intersect(m_current_clip, area);
			flushTextBatchIfOverlaps(m_draw_clip, textFlushRectangle);
			flushFillBatchIfOverlaps(m_draw_clip);
			executeRectangle(opcode, area, m_draw_clip);
			resetRectangleState();
			delete opcode->parm.rectangle;
			break;
		}

		case gOpcode::line:
			{
				gRegion draw_region = m_current_clip & lineDrawBounds(opcode->parm.line);
				flushTextBatchIfOverlaps(draw_region, textFlushLine);
				flushFillBatchIfOverlaps(draw_region);
			}
			executeLine(opcode);
			delete opcode->parm.line;
			break;

		case gOpcode::blitTransition:
		{
			++m_frame_stats.contentBlits;
			flushTextBatch();
			flushFillBatch();
			const auto& transition = *opcode->parm.blitTransition;
			GLuint current = m_texture_manager.getTexture(transition.content->after);
			GLuint previous = m_texture_manager.getTexture(transition.content->before);
			if (!current)
				transition.content->failed = true;
			eRect position = transition.position;
			position.moveBy(m_current_offset);
			if (current && !position.empty()) {
				if (transition.content->blitFlags & gPixmap::blitAlphaBlend) {
					glEnable(GL_BLEND);
					glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
				} else
					glDisable(GL_BLEND);
				const int alpha_test = gTextureShader::alphaTestMode(transition.content->blitFlags & gPixmap::blitAlphaTest,
					position.size() != transition.content->after->size(), transition.content->after->surface->bpp == 8);
				glEnable(GL_SCISSOR_TEST);
				for (const eRect& rect : m_current_clip.rects) {
					const eRect clipped = rect & position;
					if (clipped.empty()) continue;
					setGlScissor(clipped);
					m_texture_shader.drawTexture(position.x(), position.y(), position.width(), position.height(), current,
						1.0f, transition.content->radius, transition.content->edges, 0, 0, 1, 1, alpha_test, false, 0, 0, -1, -1, false, previous, previous ? transition.progress : 1.0f,
						transition.content->afterPremultiplied, transition.content->beforePremultiplied);
					++m_frame_stats.blit_rects;
					m_frame_stats.blit_pixels += rectPixels(clipped);
				}
				++m_frame_stats.blit_ops;
			}
			delete opcode->parm.blitTransition;
			break;
		}
		case gOpcode::blit:
			executeBlit(opcode);
			resetBlitState();
			if (opcode->parm.blit->pixmap)
				opcode->parm.blit->pixmap->Release();
			delete opcode->parm.blit;
			break;

		case gOpcode::clear:
			flushTextBatchIfOverlaps(m_current_clip, textFlushClear);
			flushFillBatchIfOverlaps(m_current_clip);
			executeClear(opcode);
			delete opcode->parm.fill;
			break;

		default:
			if (!opcodeCanKeepPendingText(opcode->opcode))
				flushTextBatchForReason(textFlushState);
			if (opcode->opcode == gOpcode::renderText || opcode->opcode == gOpcode::renderPara) {
				e2eglScopedTimer timer(m_frame_stats.text_build_us);
				++m_frame_stats.text_ops;
				gDC::exec(opcode);
			} else {
				e2eglScopedTimer timer(m_frame_stats.state_us);
				gDC::exec(opcode);
			}
			break;
	}
}

std::string gEGLDC::getGraphicsWindowProvider() const
{
#if defined(DREAMNEXTGEN) || defined(HAVE_AMLOGIC_FBDEV)
	return "Amlogic";
#elif defined(HAVE_VUPLUS_EGL)
	return "Vuplus";
#elif defined(HAVE_VUPLUS_MIPSEL_EGL)
	return "Vuplus MIPS";
#elif defined(HAVE_NXPL_EGL)
	return "NXPL";
#elif defined(HAVE_V3DPLATFORM_EGL)
	return "V3DPlatform";
#elif defined(HAVE_HISILICON_EGL)
	return "HiSilicon";
#elif defined(HAVE_DREAMBCM_EGL)
	return "Dreambox BCM";
#else
	return "";
#endif
}

std::string gEGLDC::getGraphicsAccelerator() const
{
	std::string info = "GLES/EGL";
#ifdef DREAMNEXTGEN
	info += ", e2ge / Dream GE2D";
	if (dreamGE2DIsActive())
		info += " active";
#endif
	return info;
}

std::string gEGLDC::getGraphicsBuffering() const
{
	const int pages = getGraphicsBufferPages();
	if (pages >= 3)
		return "triple";
	if (pages == 2)
		return "double";
	if (pages == 1)
		return "single";
	return "";
}

int gEGLDC::getGraphicsBufferPages() const
{
	return m_fb && m_fb->Available() ? m_fb->getNumPages() : 0;
}

int gEGLDC::islocked() const
{
	if (m_graphics_suspended)
		return 1;
	fbClass *fb = m_fb ? m_fb : fbClass::getInstance();
	return fb ? fb->islocked() : 0;
}

bool gEGLDC::getGraphicsPreservedSwap() const
{
	return !e2eglForceDestroyedSwap() && m_preserved_swap;
}

#ifdef HAVE_VUPLUS_MIPSEL_EGL
void gEGLDC::setNativeWindowVisible(bool visible)
{
	if (runOnRenderThread([this, visible]() { setNativeWindowVisible(visible); }))
		return;
	if (auto *provider = dynamic_cast<VuplusMipsWindowProvider*>(m_window_provider))
		provider->setVisible(visible);
}
#endif

bool gEGLDC::suspendGraphics()
{
	if (!islocked())
		eDebug("[gEGLDC] suspending graphics without fbClass lock; callers should lock painting first");
#ifdef HAVE_DREAMBCM_EGL
	// Dream BCM keeps an inter-process device lock while EGLDisplay/EGLContext remain alive;
	// a second EGL application then blocks before reaching main().
	return releaseGraphics(true);
#else
	return releaseGraphics(false);
#endif
}

bool gEGLDC::releaseGraphics(bool releaseClient)
{
	bool result = false;
	if (runOnRenderThread([&]() { result = releaseGraphics(releaseClient); }))
		return result;

	std::lock_guard<std::recursive_mutex> lock(m_egl_mutex);
	endTextureTarget();

	if (m_graphics_suspended)
		return true;

	if (!isInitialized() || m_egl_display == EGL_NO_DISPLAY || m_egl_context == EGL_NO_CONTEXT)
		return false;

	if (m_egl_surface != EGL_NO_SURFACE) {
		if (!makeCurrent()) {
			eDebug("[gEGLDC] graphics suspend failed; EGL context could not be made current");
			return false;
		}
		if (selectionDamageGesture())
			finishEventAnimation(false);
		flushFillBatch();
		flushTextBatch();
		m_texture_manager.releaseGLResources();
		deleteSceneFramebuffer();
		deleteFrameTextures();
		m_font_atlas.release();
		if (releaseClient) {
			// The EGL client is terminated below, so release every GL object first.
			m_texture_manager.releaseNativeTargets();
			m_basic_shader.release();
			m_advanced_shader.release();
			m_texture_shader.release();
			m_text_shader.release();
		}
		m_texture_manager.processDeletions();
#ifdef DREAMNEXTGEN
		m_fb_output.destroy();
		m_bound_framebuffer = 0;
#endif
		glFinish();
		unbindContext();
	}

	if (m_egl_surface != EGL_NO_SURFACE) {
		if (!eglDestroySurface(m_egl_display, m_egl_surface)) {
			eDebug("[gEGLDC] eglDestroySurface failed while suspending graphics. EGL error: 0x%x", eglGetError());
			m_font_atlas.init();
			return false;
		}
		m_egl_surface = EGL_NO_SURFACE;
	}

	if (releaseClient) {
		if (m_egl_context != EGL_NO_CONTEXT) {
			eglDestroyContext(m_egl_display, m_egl_context);
			m_egl_context = EGL_NO_CONTEXT;
		}
		if (m_egl_display != EGL_NO_DISPLAY) {
			eglTerminate(m_egl_display);
			m_egl_display = EGL_NO_DISPLAY;
		}
		eglReleaseThread();
		m_egl_major = 0;
		m_egl_minor = 0;
		m_gles_version = 0;
		m_max_texture_size = 0;
		m_preserved_swap = false;
		gles::version = 0;
		m_texture_manager.setDisplay(EGL_NO_DISPLAY);
		m_texture_manager.resetContextGeneration();
		m_egl_client_released = true;
		eDebug("[gEGLDC] EGL display and context released");
	}

#ifdef HAVE_VUPLUS_EGL
	/*
	 * The Vuplus compositor retains the last submitted OSD buffer after the
	 * EGL surface is destroyed. Remove only the native window while external
	 * framebuffer clients such as TuxText own the display.
	 */
	if (m_window_provider && m_native_window_ready) {
		if (auto *vuplus_provider = dynamic_cast<VuplusWindowProvider*>(m_window_provider)) {
			if (!vuplus_provider->suspend()) {
				eDebug("[gEGLDC] graphics suspend failed; Vuplus native window is still visible");
				return false;
			}
			m_native_window_ready = false;
		}
	}
#endif

#ifdef HAVE_NXPL_EGL
	/*
	 * Destroying the EGL surface alone leaves the last submitted NXPL buffer
	 * visible in the Broadcom compositor.  A transparent Chromium VideoHole
	 * would then reveal stale Enigma2 OSD below it.  Drop only the native OSD
	 * window while suspended; keep the display registration and Nexus client
	 * joined so refresh() can recreate the window cheaply on resume.
	 */
	if (m_window_provider && m_native_window_ready) {
		if (auto *nxpl_provider = dynamic_cast<NxplWindowProvider*>(m_window_provider)) {
			if (!nxpl_provider->suspend()) {
				eDebug("[gEGLDC] graphics suspend failed; NXPL native window is still visible");
				return false;
			}
			m_native_window_ready = false;
		}
	}
#endif

	m_preserved_swap = false;
	completeAnimation(m_pending_window_animation.completion);
	m_pending_window_animation.active = false;
	m_selection.dropPending();
	m_frame_restore_pending = false;
	invalidateSpinnerBackground(true);
	std::vector<float>().swap(m_text_batch_buffer);
	std::vector<eRect>().swap(m_text_batch_rects);
	m_text_batch_bounds_valid = false;
	std::vector<float>().swap(m_fill_batch_buffer);
	m_fill_batch_bounds = eRect::emptyRect();
	m_fill_batch_valid = false;

	/*
	 * Keep the logical resolution. Replacing the CPU backing pixmap releases
	 * its full-screen allocation while queued commands can still be disposed
	 * safely. Non-Dream providers also retain EGLDisplay and EGLContext.
	 */
	m_pixmap = new gPixmap(eSize(1, 1), 32, gPixmap::accelNever);
	m_graphics_suspended = true;
	eDebug("[gEGLDC] graphics suspended; EGL surface, frame buffers and transient texture caches released");
	return true;
}

bool gEGLDC::resumeGraphics()
{
	bool result = false;
	if (runOnRenderThread([&]() { result = resumeGraphics(); }))
		return result;

	std::lock_guard<std::recursive_mutex> lock(m_egl_mutex);
	endTextureTarget();

	if (!m_graphics_suspended)
		return true;

	if (m_egl_client_released) {
		m_pixmap = new gPixmap(eSize(std::max(1, m_width), std::max(1, m_height)), 32, gPixmap::accelNever);
		m_text_batch_buffer.reserve(MAX_BATCH_GLYPHS * 48);
		m_text_batch_rects.reserve(MAX_BATCH_GLYPHS);
		m_fill_batch_buffer.reserve(1024 * 36);
		m_native_window_ready = m_window_provider && m_window_provider->init(surfaceWidth(), surfaceHeight());
		if (!m_native_window_ready || !initEGL()) {
			cleanupEGL();
			m_graphics_suspended = true;
			m_pixmap = new gPixmap(eSize(1, 1), 32, gPixmap::accelNever);
			std::vector<float>().swap(m_text_batch_buffer);
			std::vector<eRect>().swap(m_text_batch_rects);
			std::vector<float>().swap(m_fill_batch_buffer);
			eDebug("[gEGLDC] graphics resume failed; EGL client could not be recreated");
			return false;
		}
		m_egl_client_released = false;
		m_graphics_suspended = false;
		eDebug("[gEGLDC] graphics resumed with a new EGL display and context at %dx%d logical=%dx%d",
			surfaceWidth(), surfaceHeight(), m_width, m_height);
		return true;
	}

	if (!isInitialized() || m_egl_display == EGL_NO_DISPLAY || m_egl_context == EGL_NO_CONTEXT)
		return false;

	m_pixmap = new gPixmap(eSize(std::max(1, m_width), std::max(1, m_height)), 32, gPixmap::accelNever);
	m_text_batch_buffer.reserve(MAX_BATCH_GLYPHS * 48);
	m_text_batch_rects.reserve(MAX_BATCH_GLYPHS);
	m_fill_batch_buffer.reserve(1024 * 36);
	if (!m_font_atlas.init()) {
		m_pixmap = new gPixmap(eSize(1, 1), 32, gPixmap::accelNever);
		eDebug("[gEGLDC] graphics resume failed; font atlas is unavailable");
		return false;
	}
	m_graphics_suspended = false;
	refresh();

	if (m_egl_surface == EGL_NO_SURFACE) {
		m_graphics_suspended = true;
		m_font_atlas.release();
		m_pixmap = new gPixmap(eSize(1, 1), 32, gPixmap::accelNever);
		std::vector<float>().swap(m_text_batch_buffer);
		std::vector<eRect>().swap(m_text_batch_rects);
		std::vector<float>().swap(m_fill_batch_buffer);
		eDebug("[gEGLDC] graphics resume failed; EGL surface is unavailable");
		return false;
	}

	eDebug("[gEGLDC] graphics resumed at %dx%d logical=%dx%d", surfaceWidth(), surfaceHeight(), m_width, m_height);
	return true;
}

std::string gEGLDC::getOSDAxis() const
{
	return "0 0 " + std::to_string(std::max(1, m_width)) + " " + std::to_string(std::max(1, m_height));
}

bool gEGLDC::setOSDPosition(int left, int top, int width, int height)
{
	if (width < 1 || height < 1)
		return false;

	bool result = false;
	if (runOnRenderThread([&]() { result = setOSDPosition(left, top, width, height); }))
		return result;

	std::lock_guard<std::recursive_mutex> lock(m_egl_mutex);
	endTextureTarget();
	// Always true: false makes eAVControl also program the hardware scaler.
	// A newer rect replaces a waiting one but keeps its attempt count.
	m_osd_pending = eRect(left, top, width, height);
	applyPendingOSDPosition();
	return true;
}

void gEGLDC::setOSDMapping(const eRect& rect)
{
	m_osd_left = rect.left();
	m_osd_top = rect.top();
	m_osd_width = rect.width();
	m_osd_height = rect.height();
#if defined(HAVE_NXPL_EGL) && defined(E2EGL_NXPL_SYNC_FB_DST)
	e2eglSyncNxplFramebufferDestination(m_osd_left, m_osd_top, m_osd_width, m_osd_height, m_width, m_height);
#endif
}

// Remaps once the frame can be carried over (context current, bar restored,
// complete frame); gRC retries, bounded.
bool gEGLDC::applyPendingOSDPosition()
{
	if (m_osd_pending.empty())
		return true;
	static const int max_attempts = 30;
	const eRect requested = m_osd_pending;
	const bool egl_ready = isInitialized() && m_egl_display != EGL_NO_DISPLAY && m_egl_surface != EGL_NO_SURFACE && m_egl_context != EGL_NO_CONTEXT;
	const bool last_attempt = ++m_osd_pending_attempts >= max_attempts;
	auto finish = [&](const char* how) {
		m_osd_pending = eRect();
		m_osd_pending_attempts = 0;
		m_osd_retry_us = 0;
		const eRect surface_rect = osdDestinationSurface();
		eDebug("[gEGLDC] OSD position set%s logical=%d,%d %dx%d surface=%d,%d %dx%d", how,
			m_osd_left, m_osd_top, m_osd_width, m_osd_height,
			surface_rect.x(), surface_rect.y(), surface_rect.width(), surface_rect.height());
		return true;
	};
	auto retry = [&](const char* reason) {
		m_osd_retry_us = e2eglNowUs() + 16000;
		eDebug("[gEGLDC] OSD position %d,%d %dx%d waits: %s (attempt %d)", requested.x(), requested.y(),
			requested.width(), requested.height(), reason, m_osd_pending_attempts);
		return false;
	};

	bool already_current = false;
	if (!egl_ready || !makeCurrent(&already_current)) {
		// Without a surface the mapping applies to the next frame.
		if (egl_ready && !last_attempt)
			return retry("no current context");
		setOSDMapping(requested);
		m_last_frame_valid = false;
		return finish(egl_ready ? " without context" : "");
	}

	flushFillBatch();
	flushTextBatch();
	// Restore under the old viewport before remapping.
	if (selectionDamageGesture())
		finishEventAnimation(false);
	const bool old_osd_fullscreen = m_osd_left == 0 && m_osd_top == 0 && m_osd_width == m_width && m_osd_height == m_height;
	const bool scene_frame = sceneFramebufferActive() && m_scene_frame_valid;
	const bool capturable = !scene_frame && (old_osd_fullscreen || (m_preserved_swap && !m_last_frame_valid));
	if (capturable && !m_animation_deadline)
		captureCurrentFrameAsLast();
	const bool carried = scene_frame || (m_last_frame_valid && m_last_frame_texture);
	// Retry only if a later attempt can capture; otherwise apply now.
	if (!carried && capturable && !last_attempt) {
		if (!already_current)
			releaseCurrent();
		return retry("frame capture failed");
	}

	float u0 = 0.0f, v0 = 1.0f, u1 = 1.0f, v1 = 0.0f;
	if (!scene_frame && carried) {
		u0 = (float)m_last_frame_osd.left() / m_frame_texture_width;
		u1 = (float)m_last_frame_osd.right() / m_frame_texture_width;
		v0 = 1.0f - (float)m_last_frame_osd.top() / m_frame_texture_height;
		v1 = 1.0f - (float)m_last_frame_osd.bottom() / m_frame_texture_height;
	}
	setOSDMapping(requested);

	// An abandoned capture must not become the next old frame.
	if (!m_animation_deadline && (m_pending_window_animation.active || m_selection.hasPending())) {
		deleteCompactTextures();
		finishSceneFramebufferAnimation();
	}
	completeAnimation(m_pending_window_animation.completion);
	m_pending_window_animation.active = false;
	m_selection.dropPending();
	invalidateSpinnerBackground();
	m_frame_restore_pending = false;

	if (carried) {
		bool frame_presented = false;
		if (scene_frame) {
			frame_presented = presentSceneFramebuffer();
		} else {
			bindWindowFramebuffer();
			glDisable(GL_SCISSOR_TEST);
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
			glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
			glClear(GL_COLOR_BUFFER_BIT);
			const eRect full_frame(0, 0, m_width, m_height);
			glDisable(GL_BLEND);
			m_texture_shader.drawTexture(full_frame.x(), full_frame.y(), full_frame.width(), full_frame.height(),
				m_last_frame_texture, 1.0f, 0.0f, 0, u0, v0, u1, v1, false);
			++m_frame_stats.frame_copy_draws;
			m_frame_stats.frame_copy_pixels += rectPixels(full_frame);
			frame_presented = true;
		}
		const bool swapped = swapWindowFramebuffer();
		if (swapped && frame_presented && sceneFramebufferActive())
			bindSceneFramebuffer();
	} else {
		// Out of attempts: keep the old picture rather than a cleared screen.
		m_last_frame_valid = false;
	}
	if (!already_current)
		releaseCurrent();
	return finish(carried ? "" : " without carrying the frame over");
}

gEGLDC::gEGLDC(INativeWindowProvider* window_provider, int width, int height) : gMainDC(), m_fb(nullptr) {
	int xres = width, yres = height, bpp = 32;
	gles::startErrorReports();
#if defined(HAVE_DREAMBCM_EGL)
	m_vsync_source = std::make_unique<gStbVsyncSource>();
#elif defined(DREAMNEXTGEN)
	m_vsync_source = std::make_unique<gAmlogicVsyncSource>(m_fb_output);
#endif

#ifdef DREAMNEXTGEN
	setenv("DREAM_GE2D_SURFACE_ACCEL", "1", 0);
	setenv("DREAM_GE2D_ACCEL_FILL", "1", 0);
	setenv("DREAM_GE2D_ACCEL_BLIT", "1", 0);
#endif

	if (!window_provider) {
#if defined(DREAMNEXTGEN) || defined(HAVE_VUPLUS_MIPSEL_EGL) || defined(HAVE_AMLOGIC_FBDEV) || defined(HAVE_HISILICON_EGL) || defined(HAVE_DREAMBCM_EGL) || defined(HAVE_NXPL_EGL) || defined(HAVE_V3DPLATFORM_EGL)
		m_fb = new fbClass;
		if (m_fb->Available())
			m_fb->getMode(xres, yres, bpp);
#ifdef HAVE_HISILICON_EGL
		int skin_xres = 0, skin_yres = 0, skin_bpp = 32;
		if (e2eglReadConfiguredSkinResolution(skin_xres, skin_yres, skin_bpp)) {
			xres = skin_xres;
			yres = skin_yres;
			bpp = skin_bpp;
			eDebug("[gEGLDC] Hisi early skin framebuffer mode requested %dx%dx%d", xres, yres, bpp);
		} else {
			xres = 1280;
			yres = 720;
			bpp = 32;
			eDebug("[gEGLDC] Hisi early skin framebuffer mode fallback %dx%dx%d", xres, yres, bpp);
		}
#endif
#else
		if (fbClass::getInstance())
			fbClass::getInstance()->getMode(xres, yres, bpp);
#endif
		if (!((xres == 720 && yres == 576) || (xres == 1280 && yres == 720) || (xres == 1920 && yres == 1080) || (xres == 2560 && yres == 1440))) {
			xres = 1280;
			yres = 720;
		}
		// The boot loader may leave the framebuffer at 16 bpp, but the EGL configs are RGBA8888.
		bpp = 32;
#if defined(DREAMNEXTGEN) || defined(HAVE_VUPLUS_MIPSEL_EGL) || defined(HAVE_AMLOGIC_FBDEV) || defined(HAVE_HISILICON_EGL) || defined(HAVE_DREAMBCM_EGL) || defined(HAVE_NXPL_EGL) || defined(HAVE_V3DPLATFORM_EGL)
		if (m_fb && m_fb->Available()) {
			m_fb->SetMode(xres, yres, bpp);
			m_fb->getMode(xres, yres, bpp);
		}
#endif
		width = xres;
		height = yres;
#if defined(DREAMNEXTGEN) || defined(HAVE_AMLOGIC_FBDEV)
		window_provider = new AmlogicWindowProvider(width, height);
#elif defined(HAVE_VUPLUS_EGL)
		window_provider = new VuplusWindowProvider();
#elif defined(HAVE_VUPLUS_MIPSEL_EGL)
		window_provider = new VuplusMipsWindowProvider();
#elif defined(HAVE_NXPL_EGL)
		window_provider = new NxplWindowProvider();
#elif defined(HAVE_V3DPLATFORM_EGL)
		window_provider = new V3DPlatformWindowProvider();
#elif defined(HAVE_HISILICON_EGL)
		window_provider = new HisiliconWindowProvider(width, height);
#elif defined(HAVE_DREAMBCM_EGL)
		window_provider = new DreamBcmWindowProvider(width, height);
#elif defined(HAVE_LIBSDL)
		auto* sdl_provider = new SdlWindowProvider();
		window_provider = sdl_provider;
		m_vsync_source = std::make_unique<gSdlVsyncSource>(*sdl_provider);
#endif
	}

	m_window_provider = window_provider;
	m_width = width;
	m_height = height;
	m_surface_width = width;
	m_surface_height = height;
#ifdef HAVE_VUPLUS_EGL
	m_video_mode_surface_active = true;
#else
	m_video_mode_surface_active = false;
#endif
	updateVideoModeSurfaceSize("constructor");
#if defined(HAVE_NXPL_EGL)
	if (e2eglNxplUseVideoModeSurface() && m_fb && m_fb->Available()) {
		int fb_xres = surfaceWidth(), fb_yres = surfaceHeight(), fb_bpp = bpp;
		m_fb->SetMode(surfaceWidth(), surfaceHeight(), bpp);
		m_fb->getMode(fb_xres, fb_yres, fb_bpp);
		m_surface_width = fb_xres;
		m_surface_height = fb_yres;
		eDebug("[gEGLDC] NXPL framebuffer mode initialised to %dx%dx%d logical=%dx%d", fb_xres, fb_yres, fb_bpp, m_width, m_height);
	}
#endif
	m_osd_left = 0;
	m_osd_top = 0;
	m_osd_width = width;
	m_osd_height = height;
#if defined(HAVE_NXPL_EGL) && defined(E2EGL_NXPL_SYNC_FB_DST)
	e2eglSyncNxplFramebufferDestination(m_osd_left, m_osd_top, m_osd_width, m_osd_height, m_width, m_height);
#endif
	m_egl_major = 0;
	m_egl_minor = 0;
	m_gles_version = 0;
	m_max_texture_size = 0;
	m_flip_count = 0;
	m_preserved_swap = false;
	m_native_window_ready = false;
	m_graphics_suspended = false;
	m_egl_client_released = false;
	m_surface_lost = false;
	m_surface_retry_us = 0;
	m_egl_display = EGL_NO_DISPLAY;
	m_egl_surface = EGL_NO_SURFACE;
	m_egl_context = EGL_NO_CONTEXT;
	m_last_frame_texture = 0;
	m_animation_frame_texture = 0;
	m_scene_frame_texture = 0;
	m_scene_framebuffer = 0;
	m_scene_spare_frame_texture = 0;
	m_scene_animation_old_texture = 0;
	m_last_frame_valid = false;
	m_frame_restore_pending = false;
	m_frame_texture_surface = false;
	m_frame_texture_scene_scaled = false;
	m_frame_texture_width = 0;
	m_frame_texture_height = 0;
	m_scene_frame_width = 0;
	m_scene_frame_height = 0;
	m_scene_frame_valid = false;
	m_scene_animation_old_valid = false;
	m_scene_framebuffer_unavailable = false;
	m_spinner_background_valid = false;
	m_spinner_background_width = 0;
	m_spinner_background_height = 0;
	m_spinner_background_clear = false;
	m_spinner_clear_pending = false;
	m_capture_socket_fd = -1;
	m_capture_thread_started = false;
	m_capture_thread_stop = false;
	m_frame_stats_index = 0;
	m_text_batch_bounds = eRect();
	m_text_batch_bounds_valid = false;
	m_text_batch_buffer.reserve(MAX_BATCH_GLYPHS * 48);
	m_text_batch_rects.reserve(MAX_BATCH_GLYPHS);
	m_fill_batch_bounds = eRect::emptyRect();
	m_fill_batch_color = gRGB();
	m_fill_batch_blend = false;
	m_fill_batch_valid = false;
	m_fill_batch_buffer.reserve(1024 * 36);
	resetFrameStats();

	m_pixmap = new gPixmap(eSize(width, height), 32, gPixmap::accelNever);
	if (m_window_provider) {
		m_native_window_ready = m_window_provider->init(surfaceWidth(), surfaceHeight());
		if (!m_native_window_ready)
			eDebug("[gEGLDC] native window provider init failed");
	}
}

gEGLDC::~gEGLDC() {
	stopCaptureServer();
	cleanupEGL();
	if (m_window_provider) {
		m_window_provider->cleanup();
		delete m_window_provider;
		m_window_provider = nullptr;
	}
	delete m_fb;
	m_fb = nullptr;
}

void gEGLDC::cleanupEGL() {
	if (runOnRenderThread([this]() { cleanupEGL(); }))
		return;

	std::lock_guard<std::recursive_mutex> lock(m_egl_mutex);

	// VUGLES can no longer answer context queries after its platform shuts down.
	// Release every shader here, including partially initialized ones.
	const bool contextCurrent = m_egl_display != EGL_NO_DISPLAY && m_egl_context != EGL_NO_CONTEXT &&
		m_egl_surface != EGL_NO_SURFACE && eglMakeCurrent(m_egl_display, m_egl_surface, m_egl_surface, m_egl_context);
	if (contextCurrent)
		endTextureTarget();
	else
		dropTextureTarget();
	m_basic_shader.release(contextCurrent);
	m_advanced_shader.release(contextCurrent);
	m_texture_shader.release(contextCurrent);
	m_text_shader.release(contextCurrent);
	m_font_atlas.release();
	if (m_egl_display != EGL_NO_DISPLAY) {
		if (contextCurrent) {
			m_texture_manager.releaseGLResources();
			m_texture_manager.releaseNativeTargets();
			deleteSceneFramebuffer();
			deleteFrameTextures();
#ifdef DREAMNEXTGEN
			m_fb_output.destroy();
#endif
			eglMakeCurrent(m_egl_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
		}
#ifdef DREAMNEXTGEN
		// Without a current context only the EGL images and the dma-buf are left to release.
		m_fb_output.destroy();
#endif
		if (m_egl_context != EGL_NO_CONTEXT) {
			eglDestroyContext(m_egl_display, m_egl_context);
		}
		if (m_egl_surface != EGL_NO_SURFACE) {
			eglDestroySurface(m_egl_display, m_egl_surface);
		}
		eglTerminate(m_egl_display);
	}
	m_texture_manager.resetContextGeneration();
	m_egl_display = EGL_NO_DISPLAY;
	m_egl_surface = EGL_NO_SURFACE;
	m_egl_context = EGL_NO_CONTEXT;
	m_egl_major = 0;
	m_egl_minor = 0;
	m_gles_version = 0;
	m_max_texture_size = 0;
	m_scene_frame_texture = 0;
	m_scene_framebuffer = 0;
	m_scene_spare_frame_texture = 0;
	m_scene_animation_old_texture = 0;
	m_scene_frame_width = 0;
	m_scene_frame_height = 0;
	m_scene_frame_valid = false;
	m_scene_animation_old_valid = false;
	m_scene_framebuffer_unavailable = false;
	m_last_frame_texture = 0;
	m_animation_frame_texture = 0;
	m_last_frame_valid = false;
	m_frame_restore_pending = false;
	m_frame_texture_surface = false;
	m_frame_texture_scene_scaled = false;
	m_graphics_suspended = false;
	m_deferred_restore = {};
	m_discard_compact = false;
	m_compactOld = m_compactNew = 0;
	m_texture_manager.setDisplay(EGL_NO_DISPLAY);
	gles::version = 0;
}

void gEGLDC::markSurfaceLost() {
	if (!m_surface_lost)
		eDebug("[gEGLDC] EGL window surface lost, retrying every 500 ms");
	m_surface_lost = true;
	m_surface_retry_us = e2eglNowUs();
}

void gEGLDC::setResolution(int xres, int yres, int bpp) {
	if (runOnRenderThread([=]() { setResolution(xres, yres, bpp); }))
		return;

	std::lock_guard<std::recursive_mutex> lock(m_egl_mutex);
	endTextureTarget();

	int surface_xres = xres;
	int surface_yres = yres;
#if defined(HAVE_DREAMBCM_EGL)
	if (m_surface_width > 0 && m_surface_height > 0) {
		surface_xres = m_surface_width;
		surface_yres = m_surface_height;
		if (xres > surface_xres || yres > surface_yres) {
			surface_xres = xres;
			surface_yres = yres;
		}
	}
#endif
#if defined(HAVE_VUPLUS_EGL)
	if (m_video_mode_surface_active) {
		int mode_xres = 0, mode_yres = 0;
		const std::string mode = e2eglReadTextFile("/proc/stb/video/videomode");
		if (e2eglVideoModeToSize(mode, mode_xres, mode_yres)) {
			e2eglLimitVuplusNativeSurfaceSize(mode_xres, mode_yres);
			surface_xres = mode_xres;
			surface_yres = mode_yres;
		}
	} else if (m_surface_width > 0 && m_surface_height > 0) {
		surface_xres = m_surface_width;
		surface_yres = m_surface_height;
	}
#elif defined(HAVE_NXPL_EGL)
	if (e2eglNxplUseVideoModeSurface()) {
		int mode_xres = 0, mode_yres = 0;
		const std::string mode = e2eglReadTextFile("/proc/stb/video/videomode");
		if (e2eglVideoModeToSize(mode, mode_xres, mode_yres)) {
			surface_xres = mode_xres;
			surface_yres = mode_yres;
		}
	}
#endif

	const bool surface_size_changed = m_surface_width != surface_xres || m_surface_height != surface_yres;
	const bool native_window_must_recreate = false;
	if (m_width == xres && m_height == yres && !surface_size_changed)
		return;

	const bool osd_was_fullscreen = m_osd_left == 0 && m_osd_top == 0 && m_osd_width == m_width && m_osd_height == m_height;
	const bool egl_ready = isInitialized() && m_egl_display != EGL_NO_DISPLAY && m_egl_context != EGL_NO_CONTEXT;
#if defined(HAVE_HISILICON_EGL) || defined(HAVE_AMLOGIC_FBDEV)
	// Mali retains the window buffer layout until the EGL client is released, including when shrinking.
	if (egl_ready && !m_graphics_suspended && m_egl_surface != EGL_NO_SURFACE && surface_size_changed) {
		if (releaseGraphics(true)) {
			setResolution(xres, yres, bpp);
			if (!resumeGraphics())
				eDebug("[gEGLDC] EGL could not be recreated after resizing to %dx%d", xres, yres);
			return;
		}
	}
#endif
	if (egl_ready && surface_size_changed && m_egl_surface != EGL_NO_SURFACE && makeCurrent()) {
		// Release GPU memory before the window buffers are reallocated at the new size.
		flushTextBatch();
		deleteSceneFramebuffer();
		deleteFrameTextures();
		m_texture_manager.clearContentTextureCache();
		m_texture_manager.processDeletions();
#ifdef DREAMNEXTGEN
		// The page layout changes with the mode, the placeholder surface and the context stay.
		m_fb_output.destroy();
		m_bound_framebuffer = 0;
#endif
		glFinish();
	}
#ifndef DREAMNEXTGEN
	if (egl_ready && eglGetCurrentContext() == m_egl_context)
		unbindContext();
	if (egl_ready && (surface_size_changed || native_window_must_recreate) && m_egl_surface != EGL_NO_SURFACE) {
		m_deferred_restore = {};
		eglDestroySurface(m_egl_display, m_egl_surface);
		m_egl_surface = EGL_NO_SURFACE;
	}
#endif

	m_width = xres;
	m_height = yres;
	m_surface_width = surface_xres;
	m_surface_height = surface_yres;
	m_scene_framebuffer_unavailable = false;
	if (osd_was_fullscreen) {
		m_osd_left = 0;
		m_osd_top = 0;
		m_osd_width = xres;
		m_osd_height = yres;
	}
#if defined(HAVE_NXPL_EGL) && defined(E2EGL_NXPL_SYNC_FB_DST)
	e2eglSyncNxplFramebufferDestination(m_osd_left, m_osd_top, m_osd_width, m_osd_height, m_width, m_height);
#endif
	m_pixmap = new gPixmap(eSize(xres, yres), bpp, gPixmap::accelNever);
	invalidateSpinnerBackground();
#ifdef DREAMNEXTGEN
	if (m_fb && m_fb->Available()) {
		m_fb->SetMode(xres, yres, bpp);
		m_fb->getMode(xres, yres, bpp);
		eDebug("[gEGLDC] framebuffer mode set to %dx%dx%d", xres, yres, bpp);
	}
#elif defined(HAVE_HISILICON_EGL)
	if (m_fb && m_fb->Available()) {
		int fb_xres = surface_xres, fb_yres = surface_yres, fb_bpp = bpp;
		m_fb->SetMode(surface_xres, surface_yres, bpp);
		m_fb->getMode(fb_xres, fb_yres, fb_bpp);
		m_surface_width = fb_xres;
		m_surface_height = fb_yres;
		eDebug("[gEGLDC] Hisi framebuffer mode set to %dx%dx%d logical=%dx%d", fb_xres, fb_yres, fb_bpp, m_width, m_height);
	}
#elif defined(HAVE_DREAMBCM_EGL) || defined(HAVE_AMLOGIC_FBDEV)
	if (m_fb && m_fb->Available()) {
		int fb_xres = surface_xres, fb_yres = surface_yres, fb_bpp = bpp;
		m_fb->SetMode(surface_xres, surface_yres, bpp);
		m_fb->getMode(fb_xres, fb_yres, fb_bpp);
		m_surface_width = fb_xres;
		m_surface_height = fb_yres;
		eDebug("[gEGLDC] framebuffer mode set to %dx%dx%d logical=%dx%d", fb_xres, fb_yres, fb_bpp, m_width, m_height);
	}
#elif defined(HAVE_NXPL_EGL)
	if (e2eglNxplUseVideoModeSurface() && m_fb && m_fb->Available()) {
		int fb_xres = surface_xres, fb_yres = surface_yres, fb_bpp = bpp;
		m_fb->SetMode(surface_xres, surface_yres, bpp);
		m_fb->getMode(fb_xres, fb_yres, fb_bpp);
		m_surface_width = fb_xres;
		m_surface_height = fb_yres;
		eDebug("[gEGLDC] NXPL framebuffer mode set to %dx%dx%d logical=%dx%d", fb_xres, fb_yres, fb_bpp, m_width, m_height);
	}
#endif
	if (m_graphics_suspended) {
		m_pixmap = new gPixmap(eSize(1, 1), 32, gPixmap::accelNever);
		eDebug("[gEGLDC] suspended graphics resolution changed to %dx%d surface=%dx%d",
			m_width, m_height, surfaceWidth(), surfaceHeight());
		return;
	}
	if (m_window_provider) {
		m_native_window_ready = m_window_provider->init(surfaceWidth(), surfaceHeight());
		if (!m_native_window_ready) {
			eDebug("[gEGLDC] native window provider resize init failed for %dx%d logical=%dx%d",
				surfaceWidth(), surfaceHeight(), m_width, m_height);
			markSurfaceLost();
			return;
		}
	}

	if (egl_ready) {
#ifdef DREAMNEXTGEN
		if (!createFramebufferOutput()) {
			eDebug("[gEGLDC] framebuffer output unavailable after resizing to %dx%d", m_width, m_height);
			markSurfaceLost();
			return;
		}
		m_surface_lost = false;
#else
		if (m_egl_surface == EGL_NO_SURFACE) {
			EGLNativeWindowType native_window = m_window_provider ? m_window_provider->getNativeWindow() : (EGLNativeWindowType)0;
			if (!native_window && e2eglRequiresNativeWindow()) {
				eDebug("[gEGLDC] native window is not available while resizing to %dx%d logical=%dx%d",
					surfaceWidth(), surfaceHeight(), m_width, m_height);
				markSurfaceLost();
				return;
			}
			m_egl_surface = eglCreateWindowSurface(m_egl_display, m_egl_config, native_window, nullptr);
			if (m_egl_surface == EGL_NO_SURFACE) {
				eDebug("[gEGLDC] eglCreateWindowSurface failed while resizing to %dx%d logical=%dx%d. EGL error: 0x%x",
					surfaceWidth(), surfaceHeight(), m_width, m_height, eglGetError());
				markSurfaceLost();
				return;
			}
			m_surface_lost = false;
			applySwapBehavior();
		}
#endif
		if (makeCurrent()) {
			deleteSceneFramebuffer();
			deleteFrameTextures();
			completeAnimation(m_pending_window_animation.completion);
			m_pending_window_animation.active = false;
			m_selection.dropPending();
			invalidateSpinnerBackground();
			m_flip_count = 0;
			applyWindowViewport();
			eglSwapInterval(m_egl_display, 1);
			m_basic_shader.setResolution((float)m_width, (float)m_height);
			m_advanced_shader.setResolution((float)m_width, (float)m_height);
			m_texture_shader.setResolution((float)m_width, (float)m_height);
			m_text_shader.setResolution((float)m_width, (float)m_height);
			primeEGLSurface();
			eDebug("[gEGLDC] resized EGL surface to %dx%d logical=%dx%d", surfaceWidth(), surfaceHeight(), m_width, m_height);
			releaseCurrent();
		}
	}
}

void gEGLDC::refresh() {
	if (runOnRenderThread([this]() { refresh(); }))
		return;

	std::lock_guard<std::recursive_mutex> lock(m_egl_mutex);
	endTextureTarget();

	if (!isInitialized() || m_egl_display == EGL_NO_DISPLAY || m_egl_context == EGL_NO_CONTEXT)
		return;

	bool preserve_scene = false;
#if defined(HAVE_DREAMBCM_EGL) || defined(DREAMNEXTGEN)
	if (m_egl_surface != EGL_NO_SURFACE && makeCurrent()) {
		if (sceneFramebufferActive()) {
			bindSceneFramebuffer();
			flushTextBatch();
			glFlush();
			preserve_scene = m_scene_frame_valid;
		}
		releaseCurrent();
	}
#endif

#ifdef HAVE_VUPLUS_MIPSEL_EGL
	if (m_egl_surface != EGL_NO_SURFACE) {
		if (makeCurrent()) {
			applyWindowViewport();
			eglSwapInterval(m_egl_display, 1);
			releaseCurrent();
		}
		eDebug("[gEGLDC] Vuplus MIPS refresh keeps existing EGL surface at %dx%d logical=%dx%d",
			surfaceWidth(), surfaceHeight(), m_width, m_height);
		return;
	}
	eDebug("[gEGLDC] Vuplus MIPS refresh recreates missing EGL surface at %dx%d logical=%dx%d",
		surfaceWidth(), surfaceHeight(), m_width, m_height);
#endif

#ifdef DREAMNEXTGEN
	if (m_fb && m_fb->Available()) {
		m_fb->SetMode(m_width, m_height, 32);
		eDebug("[gEGLDC] framebuffer mode refreshed to %dx%d", m_width, m_height);
	}
#elif defined(HAVE_HISILICON_EGL)
	if (m_fb && m_fb->Available()) {
		int fb_xres = surfaceWidth(), fb_yres = surfaceHeight(), fb_bpp = 32;
		m_fb->SetMode(surfaceWidth(), surfaceHeight(), 32);
		m_fb->getMode(fb_xres, fb_yres, fb_bpp);
		m_surface_width = fb_xres;
		m_surface_height = fb_yres;
		eDebug("[gEGLDC] Hisi framebuffer mode refreshed to %dx%dx%d logical=%dx%d", fb_xres, fb_yres, fb_bpp, m_width, m_height);
	}
#elif defined(HAVE_DREAMBCM_EGL) || defined(HAVE_AMLOGIC_FBDEV)
	if (m_fb && m_fb->Available()) {
		int fb_xres = surfaceWidth(), fb_yres = surfaceHeight(), fb_bpp = 32;
		m_fb->SetMode(surfaceWidth(), surfaceHeight(), 32);
		m_fb->getMode(fb_xres, fb_yres, fb_bpp);
		m_surface_width = fb_xres;
		m_surface_height = fb_yres;
		eDebug("[gEGLDC] framebuffer mode refreshed to %dx%d logical=%dx%d", surfaceWidth(), surfaceHeight(), m_width, m_height);
	}
#elif defined(HAVE_VUPLUS_EGL)
	updateVideoModeSurfaceSize("refresh");
#elif defined(HAVE_NXPL_EGL)
	updateVideoModeSurfaceSize("refresh");
	if (e2eglNxplUseVideoModeSurface() && m_fb && m_fb->Available()) {
		int fb_xres = surfaceWidth(), fb_yres = surfaceHeight(), fb_bpp = 32;
		m_fb->SetMode(surfaceWidth(), surfaceHeight(), 32);
		m_fb->getMode(fb_xres, fb_yres, fb_bpp);
		m_surface_width = fb_xres;
		m_surface_height = fb_yres;
		eDebug("[gEGLDC] NXPL framebuffer mode refreshed to %dx%dx%d logical=%dx%d", fb_xres, fb_yres, fb_bpp, m_width, m_height);
	}
#if defined(HAVE_NXPL_EGL) && defined(E2EGL_NXPL_SYNC_FB_DST)
	e2eglSyncNxplFramebufferDestination(m_osd_left, m_osd_top, m_osd_width, m_osd_height, m_width, m_height);
#endif
#elif defined(HAVE_V3DPLATFORM_EGL)
	eDebug("[gEGLDC] V3D OSD refresh recreates EGL window surface at %dx%d logical=%dx%d",
		surfaceWidth(), surfaceHeight(), m_width, m_height);
#endif

#ifdef DREAMNEXTGEN
	if (!createFramebufferOutput()) {
		eDebug("[gEGLDC] framebuffer output unavailable while refreshing %dx%d", m_width, m_height);
		markSurfaceLost();
		return;
	}
	m_surface_lost = false;
#else
	if (eglGetCurrentContext() == m_egl_context)
		unbindContext();
	if (m_egl_surface != EGL_NO_SURFACE) {
		m_deferred_restore = {};
		eglDestroySurface(m_egl_display, m_egl_surface);
		m_egl_surface = EGL_NO_SURFACE;
	}
	if (m_window_provider) {
#if defined(HAVE_V3DPLATFORM_EGL)
		if (auto *v3d_provider = dynamic_cast<V3DPlatformWindowProvider*>(m_window_provider))
			m_native_window_ready = v3d_provider->recreate(surfaceWidth(), surfaceHeight());
		else
#endif
			m_native_window_ready = m_window_provider->init(surfaceWidth(), surfaceHeight());
		if (!m_native_window_ready) {
			eDebug("[gEGLDC] native window provider refresh init failed for %dx%d logical=%dx%d",
				surfaceWidth(), surfaceHeight(), m_width, m_height);
			markSurfaceLost();
			return;
		}
	}

	EGLNativeWindowType native_window = m_window_provider ? m_window_provider->getNativeWindow() : (EGLNativeWindowType)0;
	if (!native_window && e2eglRequiresNativeWindow()) {
		eDebug("[gEGLDC] native window is not available while refreshing %dx%d logical=%dx%d",
			surfaceWidth(), surfaceHeight(), m_width, m_height);
		markSurfaceLost();
		return;
	}
	m_egl_surface = eglCreateWindowSurface(m_egl_display, m_egl_config, native_window, nullptr);
	if (m_egl_surface == EGL_NO_SURFACE) {
		eDebug("[gEGLDC] eglCreateWindowSurface failed while refreshing %dx%d logical=%dx%d. EGL error: 0x%x",
			surfaceWidth(), surfaceHeight(), m_width, m_height, eglGetError());
		markSurfaceLost();
		return;
	}
	m_surface_lost = false;
	applySwapBehavior();
#endif

	if (makeCurrent()) {
		deleteFrameTextures();
		if (!preserve_scene)
			deleteSceneFramebuffer();
		m_scene_framebuffer_unavailable = false;
		completeAnimation(m_pending_window_animation.completion);
		m_pending_window_animation.active = false;
		m_selection.dropPending();
		m_scene_animation_old_texture = 0;
		m_scene_animation_old_valid = false;
		invalidateSpinnerBackground();
		m_flip_count = 0;
		m_frame_stats_index = 0;
		resetFrameStats();
		applyWindowViewport();
		eglSwapInterval(m_egl_display, 1);
		m_basic_shader.setResolution((float)m_width, (float)m_height);
		m_advanced_shader.setResolution((float)m_width, (float)m_height);
		m_texture_shader.setResolution((float)m_width, (float)m_height);
		m_text_shader.setResolution((float)m_width, (float)m_height);
		primeEGLSurface(preserve_scene);
		if (preserve_scene && presentSceneFramebuffer()) {
			if (swapWindowFramebuffer())
				bindSceneFramebuffer();
		}
		eDebug("[gEGLDC] refreshed EGL surface at %dx%d logical=%dx%d", surfaceWidth(), surfaceHeight(), m_width, m_height);
		releaseCurrent();
	}
}

void gEGLDC::flip() {
	std::lock_guard<std::recursive_mutex> lock(m_egl_mutex);
	endTextureTarget();

	if (isInitialized() && m_egl_display != EGL_NO_DISPLAY && m_egl_surface != EGL_NO_SURFACE) {
		bool already_current;
		if (!makeCurrent(&already_current))
			return;
		if (sceneFramebufferWanted())
			bindSceneFramebuffer();
		flushTextBatch();
		// A listbox repaints its rows before it sends the animation opcode, so
		// its old frame has to be the one presented here. A running animation
		// samples that captured frame, so it must not capture intermediate output.
		if (s_egl_animation_listbox && !m_animation_deadline && !m_frame_capture_hold &&
			(m_preserved_swap || sceneFramebufferActive()))
			capturePresentedFrame();
		const bool scene_presented = presentSceneFramebuffer();
		const bool swapped = swapWindowFramebuffer();
#ifdef DREAMNEXTGEN
		// Keep composing the latest scene while HDMI output is suspended.
		if (!swapped && sceneFramebufferActive())
			bindSceneFramebuffer();
#endif
		if (swapped) {
			if (scene_presented)
				bindSceneFramebuffer();
			if (!already_current)
				releaseCurrent();
			logAndResetFrameStats();
			m_frame_restore_pending = !scene_presented && !m_preserved_swap && m_last_frame_valid;
		}
		if (!already_current && !swapped)
			releaseCurrent();
	}
}
