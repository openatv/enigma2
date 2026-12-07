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
	int radius = 0;
	uint8_t radius_edges = 0;
	ePtr<gPixmap> pixmap;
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

// Listbox focus move: the bar travels between two rows while the row pixels
// come from the frame that shows that row selected.
class SelectionBarEffect : public gAnimationEffect {
public:
	eRect from, to;
	gBarStyle bar;
	bool isSelection() const override { return true; }
	gAnimationEasing easing() const override { return gAnimationEasingSmoothStep; }
	eRect damage() const override { return from | to; }
	void compose(gEGLDC& dc, const gAnimationFrame& frame) const override;
};

// Window show/hide from a scene or a captured full frame.
class WindowEffect : public gAnimationEffect {
public:
	eRect source;
	bool show = true;
	int style = 0;
	void compose(gEGLDC& dc, const gAnimationFrame& frame) const override;
};

// Window show/hide from the small compact snapshots.
class CompactWindowEffect : public gAnimationEffect {
public:
	eRect source;
	bool show = true;
	int style = 0;
	void compose(gEGLDC& dc, const gAnimationFrame& frame) const override;
};

#endif
