#include <lib/gdi/ganimation.h>

#include <algorithm>
#include <time.h>

float gAnimationEase(gAnimationEasing easing, float t) {
	t = std::min(1.0f, std::max(0.0f, t));
	switch (easing) {
	case gAnimationEasingLinear:
		return t;
	case gAnimationEasingEaseOut: {
		const float inv = 1.0f - t;
		return 1.0f - inv * inv;
	}
	case gAnimationEasingSmoothStep:
	default:
		return t * t * (3.0f - 2.0f * t);
	}
}

unsigned long long gAnimationNowUs() {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (unsigned long long)ts.tv_sec * 1000000ULL + (unsigned long long)ts.tv_nsec / 1000ULL;
}

void gAnimationClock::start(unsigned long long nowUs, int durationMs, gAnimationEasing easing, bool loop, bool yoyo) {
	m_startUs = nowUs;
	m_durationMs = durationMs;
	m_easing = easing;
	m_loop = loop;
	m_yoyo = yoyo;
	m_active = durationMs > 0;
}

void gAnimationClock::stop() {
	m_active = false;
}

gAnimationState gAnimationClock::sample(unsigned long long nowUs) const {
	gAnimationState state;
	if (!m_active || m_durationMs <= 0) {
		state.value = gAnimationEase(m_easing, 1.0f);
		return state;
	}

	// Clock skew must not rewind motion.
	const long long elapsedUs = nowUs > m_startUs ? (long long)(nowUs - m_startUs) : 0;

	if (m_loop) {
		const unsigned long long durationUs = (unsigned long long)m_durationMs * 1000ULL;
		const unsigned long long elapsed = (unsigned long long)elapsedUs;
		state.iteration = elapsed / durationUs;
		float t = (float)(elapsed % durationUs) / (float)durationUs;
		if (m_yoyo && (state.iteration & 1))
			t = 1.0f - t;
		state.t = t;
		state.value = gAnimationEase(m_easing, t);
		state.done = false;
		return state;
	}

	state.t = std::min(1.0f, (float)elapsedUs / ((float)m_durationMs * 1000.0f));
	state.value = gAnimationEase(m_easing, state.t);
	state.done = state.t >= 1.0f;
	return state;
}
