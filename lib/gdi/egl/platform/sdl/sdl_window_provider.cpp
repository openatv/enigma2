#include <lib/base/eerror.h>
#include <lib/base/ebase.h>
#include <lib/driver/rcsdl.h>
#include <lib/gdi/egl/platform/sdl/sdl_window_provider.h>

#ifdef HAVE_WAYLAND_EGL
#include <wayland-egl.h>
#endif

SdlWindowProvider::SdlWindowProvider()
	: m_window(nullptr), m_native_display(EGL_DEFAULT_DISPLAY), m_native_window(0), m_width(0), m_height(0),
	  m_inputTimer(nullptr)
#ifdef HAVE_WAYLAND_EGL
	, m_wl_egl_window(nullptr)
#endif
{}

SdlWindowProvider::~SdlWindowProvider() {
	cleanup();
}

bool SdlWindowProvider::init(int width, int height) {
	m_width = width;
	m_height = height;

	if (!SDL_WasInit(SDL_INIT_VIDEO) && SDL_Init(SDL_INIT_VIDEO) < 0) {
		eDebug("[SdlWindowProvider] failed to initialize sdl2: %s", SDL_GetError());
		return false;
	}

	// Resolution changes call init() again without cleanup; keep the window.
	if (m_window) {
		SDL_SetWindowSize(m_window, width, height);
#ifdef HAVE_WAYLAND_EGL
		if (m_wl_egl_window)
			wl_egl_window_resize(m_wl_egl_window, width, height, 0, 0);
#endif
		return true;
	}

	m_window = SDL_CreateWindow("Enigma2 GLES3.0 Debug Window", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height, SDL_WINDOW_OPENGL | SDL_WINDOW_SHOWN);

	if (!m_window) {
		eDebug("[SdlWindowProvider] failed to create sdl2 window: %s", SDL_GetError());
		return false;
	}

	if (!extractNativeHandles()) {
		eDebug("[SdlWindowProvider] failed to extract native handles from sdl2 window.");
		SDL_DestroyWindow(m_window);
		m_window = nullptr;
		return false;
	}

	updateRefreshRate();
	SDL_RaiseWindow(m_window);
#if SDL_VERSION_ATLEAST(2, 0, 5)
	SDL_SetWindowInputFocus(m_window);
#endif

	// SDL was initialised on this thread; poll its event queue here.
	if (eApp && !m_inputTimer) {
		m_inputTimer = eTimer::create(eApp);
		CONNECT(m_inputTimer->timeout, SdlWindowProvider::pollInput);
		m_inputTimer->start(20);
		eDebug("[SdlWindowProvider] keyboard input enabled");
	}

	return true;
}

// SDL video calls belong to the thread that initialised SDL; others read refreshRate().
void SdlWindowProvider::updateRefreshRate() {
	SDL_DisplayMode mode;
	const int display = SDL_GetWindowDisplayIndex(m_window);
	const int rate = display >= 0 && SDL_GetCurrentDisplayMode(display, &mode) == 0 ? mode.refresh_rate : 0;
	if (m_refresh_rate.exchange(rate) != rate)
		eDebug("[SdlWindowProvider] display %d refresh rate %d Hz", display, rate);
}

void SdlWindowProvider::pollInput() {
	SDL_Event event;
	while (SDL_PollEvent(&event)) {
		switch (event.type) {
			case SDL_KEYDOWN:
			case SDL_KEYUP:
				if (eSDLInputDriver *driver = eSDLInputDriver::getInstance())
					driver->keyPressed(&event.key);
				break;
			case SDL_WINDOWEVENT:
				// The window may have moved to another display.
				if (event.window.event == SDL_WINDOWEVENT_MOVED
#if SDL_VERSION_ATLEAST(2, 0, 18)
					|| event.window.event == SDL_WINDOWEVENT_DISPLAY_CHANGED
#endif
				)
					updateRefreshRate();
				break;
			case SDL_QUIT: {
				extern void quitMainloop(int exitCode);
				quitMainloop(0);
				break;
			}
			default:
				break;
		}
	}
}

bool SdlWindowProvider::extractNativeHandles() {
	SDL_SysWMinfo wm_info;
	SDL_VERSION(&wm_info.version);

	if (!SDL_GetWindowWMInfo(m_window, &wm_info)) {
		eDebug("[SdlWindowProvider] SDL_GetWindowWMInfo failed: %s", SDL_GetError());
		return false;
	}

	switch (wm_info.subsystem) {
#if defined(SDL_VIDEO_DRIVER_X11)
		case SDL_SYSWM_X11:
			m_native_display = reinterpret_cast<EGLNativeDisplayType>(wm_info.info.x11.display);
			m_native_window = reinterpret_cast<EGLNativeWindowType>(wm_info.info.x11.window);
			eDebug("[SdlWindowProvider] running on X11");
			return true;
#endif

#if defined(SDL_VIDEO_DRIVER_WAYLAND)
		case SDL_SYSWM_WAYLAND:
#ifdef HAVE_WAYLAND_EGL
			// EGL needs a wl_egl_window around SDL's wl_surface.
			m_wl_egl_window = wl_egl_window_create(wm_info.info.wl.surface, m_width, m_height);
			if (!m_wl_egl_window) {
				eDebug("[SdlWindowProvider] wl_egl_window_create failed");
				return false;
			}
			m_native_display = reinterpret_cast<EGLNativeDisplayType>(wm_info.info.wl.display);
			m_native_window = reinterpret_cast<EGLNativeWindowType>(m_wl_egl_window);
			eDebug("[SdlWindowProvider] running on Wayland");
			return true;
#else
			eDebug("[SdlWindowProvider] Wayland backend requires --with-wayland-egl");
			return false;
#endif
#endif

#if defined(SDL_VIDEO_DRIVER_WINDOWS)
		case SDL_SYSWM_WINDOWS:
			m_native_display = EGL_DEFAULT_DISPLAY; // often sufficient on windows
			m_native_window = reinterpret_cast<EGLNativeWindowType>(wm_info.info.win.window);
			eDebug("[SdlWindowProvider] running on Windows");
			return true;
#endif

		default:
			eDebug("[SdlWindowProvider] unsupported sdl subsystem target: %d", wm_info.subsystem);
			return false;
	}
}

EGLNativeDisplayType SdlWindowProvider::getNativeDisplay() {
	return m_native_display;
}

EGLNativeWindowType SdlWindowProvider::getNativeWindow() {
	return m_native_window;
}

void SdlWindowProvider::cleanup() {
	if (m_inputTimer) {
		m_inputTimer->stop();
		m_inputTimer = nullptr;
	}
#ifdef HAVE_WAYLAND_EGL
	if (m_wl_egl_window) {
		wl_egl_window_destroy(m_wl_egl_window);
		m_wl_egl_window = nullptr;
	}
#endif
	if (m_window) {
		SDL_DestroyWindow(m_window);
		m_window = nullptr;
	}
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
}