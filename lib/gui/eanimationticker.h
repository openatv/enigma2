#ifndef __lib_gui_eanimationticker_h
#define __lib_gui_eanimationticker_h

#include <lib/base/smartptr.h>
#include <lib/gdi/ganimation.h>
#include <functional>

class eTimer;

/* Drives main-thread animations from the shared wall clock.
   sample() is for paint time only. start() performs one immediate step, and that step may
   restart or stop the ticker; local copies and a generation guard make this safe. It must
   not destroy the ticker or its owner, because tick()/start() still read member state after
   the step returns. A looping ticker never reports done, so its owner must call stop(). */
class eAnimationTicker {
public:
	using Step = std::function<void(float t, float value)>;
	eAnimationTicker();
	eAnimationTicker(const eAnimationTicker&) = delete;
	eAnimationTicker& operator=(const eAnimationTicker&) = delete;
	~eAnimationTicker();
	void start(int durationMs, gAnimationEasing easing, Step step, bool loop = false, bool yoyo = false);
	void stop();
	/* paint-time eased value, no state change */
	float sample() const { return m_clock.sample(gAnimationNowUs()).value; }
private:
	void tick();
	ePtr<eTimer> m_timer; /* created lazily on first start */
	gAnimationClock m_clock;
	Step m_step;
	unsigned int m_generation = 0;
	bool m_active = false;
};

#endif
