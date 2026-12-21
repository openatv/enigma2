#pragma once

#include <algorithm>
#include <cstdlib>
#include <cstring>

// Vsync timing for event animation pacing. Platform present code feeds it,
// renderEventFrame reads it; both run on the render thread.
// Without a period and a recent vsync it reports no deadline, and callers
// keep their fixed frame delays.
class gVsyncClock {
public:
	// Refresh period of an enigma2 video mode such as "720p50", "1080i",
	// "2160p30" or "pal"; 0 if unknown.
	static unsigned int periodFromVideoMode(const char* mode) {
		if (!mode || !*mode)
			return 0;
		if (!strncmp(mode, "pal60", 5))
			return 16667;
		if (!strncmp(mode, "pal", 3))
			return 20000;
		if (!strncmp(mode, "ntsc", 4))
			return 16667;
		const char* scan = mode;
		while (*scan >= '0' && *scan <= '9')
			++scan;
		if (scan == mode || (*scan != 'p' && *scan != 'i'))
			return 0;
		const char* rate = scan + 1;
		if (!*rate || *rate == '\n') {
			// enigma2 names the 60 Hz modes without a rate, except 576 lines.
			return atoi(mode) == 576 ? 20000 : 16667;
		}
		char* end = nullptr;
		const long hz = strtol(rate, &end, 10);
		if (end == rate || (*end && *end != '\n') || hz < 20 || hz > 120)
			return 0;
		return (unsigned int)((1000000 + hz / 2) / hz);
	}

	// A new period drops the phase: the next observed vsync sets it again.
	// True if it changed; the source has to forget its last vsync as well.
	bool setPeriod(unsigned int periodUs) {
		if (periodUs == m_period)
			return false;
		m_period = periodUs;
		m_last = 0;
		m_busy = 0;
		m_earliest = 0;
		return true;
	}

	// A vsync, or a present that returned at one.
	void observe(unsigned long long us) { m_last = us; }

	// A frame due at dueUs started at startedUs. It is late when the render thread
	// was still drawing the UI; the next frames keep that much more slack, less
	// with every frame that starts on time.
	void frameStarted(unsigned long long dueUs, unsigned long long startedUs) {
		const unsigned long long late = startedUs > dueUs ? startedUs - dueUs : 0;
		m_busy = std::max((unsigned int)std::min<unsigned long long>(late, m_period), m_busy - m_busy / 16);
	}

	unsigned int period() const { return m_period; }

	// When to start drawing so the frame is submitted leadUs before the first
	// vsync it can still reach. A late caller skips to the vsync after.
	// 0 without a period or with a phase older than kMaxAgePeriods.
	unsigned long long frameDeadline(unsigned long long now, unsigned int leadUs) const {
		if (!m_period || !m_last || now < m_last || now - m_last > kMaxAgePeriods * m_period)
			return 0;
		const unsigned long long ready = now + leadUs - m_last;
		unsigned long long periods = (ready + m_period - 1) / m_period;
		if (!periods)
			periods = 1;
		return m_last + periods * m_period - leadUs;
	}

	// When to start the next frame if the last one started at startedUs and the
	// slowest one took workUs, 0 as above.
	// Late in the period, so the render thread serves opcodes instead of
	// waiting in the present.
	unsigned long long nextStart(unsigned long long now, unsigned long long startedUs, unsigned int workUs, bool presentInLead) {
		const unsigned int half = m_period / 2;
		const unsigned int lead = std::max(std::min(5000U, half), workUs + 4000U);
		if (presentInLead)
			return frameDeadline(now, std::min(lead, half));
		// No slack left to wait: waiting would miss every second vsync. Start at
		// once, the blocking present keeps the rate.
		const bool noSlack = lead + m_busy + 2000U > m_period;
		const unsigned long long start = noSlack ? (frameDeadline(now, half) ? now : 0) : frameDeadline(now, lead + m_busy);
		if (!start)
			return 0;
		// Not every present blocks, however long it takes. Allow one start per period
		// on average; a late one earns up to two early ones, they refill the swap
		// queue. The period can be nominal, so allow slightly more.
		const unsigned long long burst = 2ULL * m_period;
		m_earliest = std::min(std::max(m_earliest + burst, startedUs) - burst, startedUs) + m_period - m_period / 16;
		return std::max(start, m_earliest);
	}

private:
	static constexpr unsigned long long kMaxAgePeriods = 50;
	unsigned int m_period = 0;
	unsigned long long m_last = 0;
	unsigned int m_busy = 0;
	unsigned long long m_earliest = 0;
};

// Platform side of vsync pacing: where the refresh period and the vsync phase
// come from. Called on the render thread. Read vsync times the platform
// already produces; a second waiter on the same vsync event can split them.
class gVsyncSource {
public:
	virtual ~gVsyncSource() = default;
	// Refresh period of the output, read once per gesture; 0 keeps fixed delays.
	virtual unsigned int periodUs() = 0;
	// CLOCK_MONOTONIC time of a recent vsync in us, 0 if none is known.
	virtual unsigned long long lastVsyncUs() = 0;
	// The output mode changed: a vsync seen before says nothing about the phase.
	virtual void reset() {}
	// A present that ran from startUs to endUs.
	virtual void presented(unsigned long long /*startUs*/, unsigned long long /*endUs*/) {}
	// The present returns at once and its flip latches at the next vsync, so
	// the lead before that vsync has to cover the present as well.
	virtual bool presentInLead() const { return false; }
};
