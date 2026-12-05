#include <lib/base/eerror.h>
#include <lib/gdi/egl/platform/amlogic/amlogic_window_provider.h>

AmlogicWindowProvider::AmlogicWindowProvider(int width, int height) {
	m_native_window.width = static_cast<unsigned short>(width);
	m_native_window.height = static_cast<unsigned short>(height);
}

AmlogicWindowProvider::~AmlogicWindowProvider() {
	// nothing to tear down: fbdev_window is stack-allocated
}

bool AmlogicWindowProvider::init(int width, int height) {
	// Mali fbdev uses the requested surface dimensions as its native window.
	m_native_window.width = static_cast<unsigned short>(width);
	m_native_window.height = static_cast<unsigned short>(height);
	eDebug("[AmlogicWindowProvider] init %dx%d", width, height);
	return true;
}

EGLNativeDisplayType AmlogicWindowProvider::getNativeDisplay() {
	// Mali EGL opens its display without a native handle.
	return EGL_DEFAULT_DISPLAY;
}

EGLNativeWindowType AmlogicWindowProvider::getNativeWindow() {
	// GTMedia uses a window surface, Dreambox uses a pbuffer.
	return reinterpret_cast<EGLNativeWindowType>(&m_native_window);
}

void AmlogicWindowProvider::cleanup() {
	// Nothing to release.
}
