#ifndef __lib_gdi_egl_ganimationeffects_h
#define __lib_gdi_egl_ganimationeffects_h

#include <lib/gdi/erect.h>
#include <lib/gdi/ganimation.h>
#include <lib/gdi/gpixmap.h>

#include <memory>
#include <vector>

class gEGLDC;
struct gAnimationFrame;

// Appearance of a moving focus bar, independent of what is moving.
struct gBarStyle {
	gRGB color;
	std::vector<gRGB> gradient;
	uint8_t gradient_orientation = 0;
	bool gradient_alpha_blend = false;
	// The base color is painted below the gradient and the rounded shape.
	bool filled = false;
	gRGB base;
	int radius = 0;
	uint8_t radius_edges = 0;
	ePtr<gPixmap> pixmap;
};

// Rounded corners of an animated window.
struct gWindowCorners {
	eRect window; // also what is off the screen
	int radius = 0;
	uint8_t edges = 0;
};

class gAnimationEffect {
public:
	virtual ~gAnimationEffect() = default;
	virtual bool isSelection() const { return false; }
	virtual gAnimationEasing easing() const { return gAnimationEasingEaseOut; }
	// Static region the effect changes; empty means the whole frame. Only
	// selection effects return a region, and the event renderer/finisher only
	// honour it together with isSelection().
	virtual eRect damage() const { return eRect(); }
	virtual void compose(gEGLDC& dc, const gAnimationFrame& frame) const = 0;
};


// Window show/hide from a scene or a captured full frame.
class WindowEffect : public gAnimationEffect {
public:
	eRect source;
	bool show = true;
	int style = 0;
	gWindowCorners corners;
	void compose(gEGLDC& dc, const gAnimationFrame& frame) const override;
};

// Window show/hide from the small compact snapshots.
class CompactWindowEffect : public gAnimationEffect {
public:
	eRect source;
	bool show = true;
	int style = 0;
	gWindowCorners corners;
	void compose(gEGLDC& dc, const gAnimationFrame& frame) const override;
};

#endif
