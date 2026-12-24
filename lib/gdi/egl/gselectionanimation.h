#ifndef __lib_gdi_egl_gselectionanimation_h
#define __lib_gdi_egl_gselectionanimation_h

#include <lib/gdi/egl/ganimationeffects.h>
#include <utility>

class gEGLDC;
struct gAnimationFrame;

struct gSelectionSpec : gSelectionMove {
	gBarStyle bar;

	// ePtr has copy-only assignment. Transfer the vector separately so the
	// generated copy assignment does not duplicate it.
	void takeFrom(gSelectionSpec& other) {
		std::vector<gRGB> gradient;
		gradient.swap(other.bar.gradient);
		*this = other;
		bar.gradient.swap(gradient);
		// Do not keep the windows' buffers.
		other.windows.reset();
	}
};

// Event mode: start(), retarget(), advance() per frame. Sync mode: compose() with eased progress.
class gSelectionAnimation : public gAnimationEffect {
public:
	struct Step {
		bool reached = false;
		bool landing = false;
	};

	gSelectionAnimation() = default;
	explicit gSelectionAnimation(gSelectionSpec spec) : m_spec(std::move(spec)) {}

	static void setSpeed(int speed);
	static int rowDurationMs();
	static int span(const eRect& from, const eRect& to);
	static int distance(const eRect& first, const eRect& second);
	static int durationMs(int distance_px, int span_px);

	const eRect& from() const { return m_spec.from; }
	const eRect& to() const { return m_spec.to; }
	const eRect& bounds() const { return m_spec.bounds; }
	bool wrapped() const { return m_spec.wrapped; }
	unsigned long long source() const { return m_spec.source; }

	void start(unsigned long long now_us);
	void retarget(gSelectionSpec& spec, unsigned long long now_us);
	Step advance(unsigned long long now_us);
	void startSync() { m_sync = true; }

	bool reached() const { return m_reached; }
	float velocity() const { return m_velocity; }
	float intervalMs() const { return m_interval_ms; }
	unsigned long long pressUs() const { return m_spec.press_us; }
	unsigned long long previousPressUs() const { return m_spec.previous_press_us; }
	// 1..16 ms; 20 ms once after a wrap landing.
	float nextFrameDelayMs() const;

	bool isSelection() const override { return true; }
	gAnimationEasing easing() const override { return gAnimationEasingSmoothStep; }
	eRect damage() const override { return m_spec.from | m_spec.to; }
	void compose(gEGLDC& dc, const gAnimationFrame& frame) const override;

private:
	static float wrapVelocity(float distance_px, int row_px);
	static float repeatVelocity(float distance_px, int row_px, float interval_ms, float configured);

	gSelectionSpec m_spec;
	bool m_sync = false;

	float m_x = 0.0f;
	float m_y = 0.0f;
	float m_target_x = 0.0f;
	float m_target_y = 0.0f;
	float m_velocity = 0.0f;
	float m_configured_velocity = 0.0f;
	unsigned long long m_target_us = 0;
	unsigned long long m_last_frame_us = 0;
	bool m_wrap_landing = false;
	bool m_landing_pending = false;
	bool m_snap_after_landing = false;
	bool m_landing_hold = false;
	float m_landing_x = 0.0f;
	float m_landing_y = 0.0f;
	bool m_reached = false;
	float m_interval_ms = 0.0f;
	eRect m_moving;
};

#endif
