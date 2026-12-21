#pragma once

#include <atomic>

#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>
#include <lib/base/ebase.h>
#include <lib/gdi/egl/inative_window_provider.h>

struct wl_egl_window;

class SdlWindowProvider : public INativeWindowProvider {
private:
	SDL_Window* m_window;

	EGLNativeDisplayType m_native_display;
	EGLNativeWindowType m_native_window;

	int m_width;
	int m_height;
	std::atomic<int> m_refresh_rate{0};
#ifdef HAVE_WAYLAND_EGL
	struct wl_egl_window* m_wl_egl_window;
#endif

	ePtr<eTimer> m_inputTimer;

	bool extractNativeHandles();
	void pollInput();
	void updateRefreshRate();

public:
	SdlWindowProvider();
	virtual ~SdlWindowProvider();

	bool init(int width, int height) override;
	EGLNativeDisplayType getNativeDisplay() override;
	EGLNativeWindowType getNativeWindow() override;
	void cleanup() override;

	// Hz of the display showing the window, 0 if unknown. Any thread.
	int refreshRate() const { return m_refresh_rate.load(); }

	// optional: access to the sdl window to handle events (keyboard, mouse) later
	SDL_Window* getSdlWindow() const { return m_window; }
};