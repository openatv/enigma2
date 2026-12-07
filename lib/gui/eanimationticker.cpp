#include <lib/gui/eanimationticker.h>
#include <lib/base/ebase.h>
#include <utility>

eAnimationTicker::eAnimationTicker() = default;

eAnimationTicker::~eAnimationTicker()
{
	stop();
}

void eAnimationTicker::start(int durationMs, gAnimationEasing easing, Step step, bool loop, bool yoyo)
{
	if (m_timer)
		m_timer->stop();
	++m_generation;
	m_step = std::move(step);
	const unsigned long long now = gAnimationNowUs();
	m_clock.start(now, durationMs, easing, loop, yoyo);
	m_active = true;
	const gAnimationState state = m_clock.sample(now);
	if (state.done)
		m_active = false;
	const unsigned int generation = m_generation;
	if (auto immediate = m_step; immediate) /* local copy: the step may restart us */
		immediate(state.t, state.value);
	if (generation != m_generation || !m_active)
		return;
	if (!m_timer) {
		m_timer = eTimer::create(eApp);
		CONNECT(m_timer->timeout, eAnimationTicker::tick);
	}
	m_timer->start(16, false);
}

void eAnimationTicker::stop()
{
	/* m_step stays: a running step may call stop(), and calls use a local copy. */
	if (m_timer)
		m_timer->stop();
	m_clock.stop();
	m_active = false;
}

void eAnimationTicker::tick()
{
	if (!m_active)
		return;
	const gAnimationState state = m_clock.sample(gAnimationNowUs());
	const unsigned int generation = m_generation;
	if (auto step = m_step; step) /* local copy: the step may restart or stop us */
		step(state.t, state.value);
	if (state.done && generation == m_generation)
		stop();
}
