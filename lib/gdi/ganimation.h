#ifndef __lib_gdi_ganimation_h
#define __lib_gdi_ganimation_h

#include <lib/gdi/erect.h>
#include <lib/gdi/gpixmap.h>
#include <lib/gdi/region.h>
#include <memory>
#include <vector>

// Progress is wall-clock based so frame timing never changes motion, and the clock stays GL-free so non-EGL builds share it.

enum gAnimationEasing {
	gAnimationEasingLinear,
	gAnimationEasingSmoothStep,
	gAnimationEasingEaseOut,
};

float gAnimationEase(gAnimationEasing easing, float t);

unsigned long long gAnimationNowUs();

// A window in front of the listbox that lets something behind it show through.
struct gWindowCover {
	eRect rect;
	// The buffer of a translucent window. Opaque ones have only their smoothed outline.
	ePtr<gPixmap> picture;
	gRGB color;
	std::vector<gRGB> gradient;
	uint8_t gradient_orientation = 0;
	int radius = 0;
	uint8_t radius_edges = 0;
};

struct gSelectionMove {
	eRect from, to;
	// The index wrapped past the list end.
	bool wrapped = false;
	// Listbox lifetime token and its latest press times.
	unsigned long long source = 0;
	unsigned long long press_us = 0;
	unsigned long long previous_press_us = 0;
	// Key moves coalesced into this paint, not rows skipped.
	unsigned int key_presses = 0;
	// Listbox rect; without a scene FBO every copy stays inside it.
	eRect bounds;
	// The part of the listbox hidden by widgets or windows in front of it, and the
	// windows drawn over the bar, front to back.
	gRegion covered;
	std::shared_ptr<const std::vector<gWindowCover>> windows;
};

struct gAnimationState {
	float t = 1.0f;
	float value = 1.0f;
	bool done = true;
	unsigned long long iteration = 0;
};

/* Progress follows the wall clock. sample() is read-only, so it is safe to call at paint time.
   A looping clock never reports done; the owner must call stop() to end it. yoyo reverses
   direction on every other iteration, and iteration counts completed cycles. */
class gAnimationClock {
public:
	void start(unsigned long long nowUs, int durationMs, gAnimationEasing easing = gAnimationEasingSmoothStep, bool loop = false, bool yoyo = false);
	void stop();
	gAnimationState sample(unsigned long long nowUs) const;

private:
	unsigned long long m_startUs = 0;
	int m_durationMs = 0;
	gAnimationEasing m_easing = gAnimationEasingSmoothStep;
	bool m_loop = false;
	bool m_yoyo = false;
	bool m_active = false;
};

#endif
