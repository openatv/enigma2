#pragma once

#include <lib/gdi/egl/gswapvsyncsource.h>
#include <lib/gdi/egl/platform/sdl/sdl_window_provider.h>

// SDL reports the refresh rate but no vsync time.
class gSdlVsyncSource : public gSwapVsyncSource {
public:
	// The provider belongs to gEGLDC and outlives every present.
	explicit gSdlVsyncSource(const SdlWindowProvider& provider) : m_provider(provider) {}

	unsigned int periodUs() override {
		const int hz = m_provider.refreshRate();
		return hz >= 20 && hz <= 500 ? (unsigned int)((1000000 + hz / 2) / hz) : 0;
	}

private:
	const SdlWindowProvider& m_provider;
};
