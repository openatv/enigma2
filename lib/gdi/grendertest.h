#pragma once

#include <lib/gdi/gpixmap.h>
#include <string>
#ifndef SWIG
#include <array>

// Wall-clock renderer counters, not GPU timer-query measurements.
struct gRenderTestFrame {
	std::array<unsigned long long, 34> values;
};
#endif

class gRenderTest {
	static int paintFixture(ePtr<gPixmap>& output, int pattern);
public:
	static bool startCapture(int limit = 4096);
	static std::string stopCapture();
	static SWIG_VOID(int) createPixmap(ePtr<gPixmap>& SWIG_OUTPUT, int width, int height, int bpp, bool alpha = true, int accel = 0);
	static std::string pixmapInfo(ePtr<gPixmap>& pixmap);
	static SWIG_VOID(int) createAlphaRamp(ePtr<gPixmap>& SWIG_OUTPUT, int width, int height, int bpp, int accel = -1);
	static SWIG_VOID(int) createPaintedPixmap(ePtr<gPixmap>& SWIG_OUTPUT, int pattern, int accel, int width = 320, int height = 160);
	static int paintPixmap(ePtr<gPixmap>& pixmap, int pattern);
	static int verifyColorBars(ePtr<gPixmap>& pixmap);
	static int verifyPadding(ePtr<gPixmap>& pixmap);
#ifndef SWIG
	static void recordFrame(const gRenderTestFrame& frame);
#endif
};
