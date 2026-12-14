#ifndef __lib_gdi_ganimation_h
#define __lib_gdi_ganimation_h

#include <lib/gdi/erect.h>

// Progress is wall-clock based so frame timing never changes motion, and the clock stays GL-free so non-EGL builds share it.

enum gAnimationEasing {
	gAnimationEasingLinear,
	gAnimationEasingSmoothStep,
	gAnimationEasingEaseOut,
};

float gAnimationEase(gAnimationEasing easing, float t);

unsigned long long gAnimationNowUs();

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
