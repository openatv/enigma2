#pragma once

#include <fstream>
#include <string>

#include <lib/gdi/egl/gvsyncclock.h>

// Phase from the present: a swap that blocked returns at a steady point of the
// refresh. On VC5 that is the vsync that frees a buffer (dm900: within 2 ms),
// on Wayland the compositor's frame callback. Pacing only needs it steady.
class gSwapVsyncSource : public gVsyncSource {
public:
	unsigned long long lastVsyncUs() override { return m_last; }

	void reset() override { m_last = 0; }

	void presented(unsigned long long startUs, unsigned long long endUs) override {
		// A short swap had a free buffer and says nothing about the refresh.
		if (endUs - startUs >= 1000)
			m_last = endUs;
	}

private:
	unsigned long long m_last = 0;
};

// Set-top boxes: period of the enigma2 video mode.
class gStbVsyncSource : public gSwapVsyncSource {
public:
	unsigned int periodUs() override {
		std::ifstream file("/proc/stb/video/videomode");
		std::string mode;
		std::getline(file, mode);
		return gVsyncClock::periodFromVideoMode(mode.c_str());
	}
};
