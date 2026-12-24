#include <lib/gdi/egl/gselectiongesture.h>
#include <algorithm>
#include <utility>

void gSelectionGesture::queue(gSelectionSpec spec, gAnimationToken completion) {
	completeAnimation(m_pending_completion);
	m_pending = true;
	// Clamp bar opacity once per target for all frames, including sync fallback.
	if (!spec.bar.pixmap) {
		constexpr auto minimum = static_cast<unsigned char>((1.0f - gBarStyle::animationAlpha) * 255.0f);
		spec.bar.color.a = std::max(spec.bar.color.a, minimum);
		for (auto& color : spec.bar.gradient)
			color.a = std::max(color.a, minimum);
	}
	m_pending_spec.takeFrom(spec);
	m_pending_completion = std::move(completion);
}

bool gSelectionGesture::takePending(gSelectionSpec& spec, gAnimationToken& completion) {
	if (!m_pending)
		return false;
	spec.takeFrom(m_pending_spec);
	completion = std::move(m_pending_completion);
	m_pending = false;
	m_pending_spec.bar.pixmap = nullptr;
	m_pending_spec.windows.reset();
	return true;
}

void gSelectionGesture::dropPending() {
	completeAnimation(m_pending_completion);
	m_pending = false;
	m_pending_spec.bar.pixmap = nullptr;
	m_pending_spec.windows.reset();
}

void gSelectionGesture::dropPending(unsigned long long source) {
	if (m_pending && (!source || m_pending_spec.source == source))
		dropPending();
}

void gSelectionGesture::endCycle() {
	m_repaint_pending = false;
	m_interrupted = false;
	m_scene_paint_started = false;
	m_bar_erased = false;
	m_dirty = eRect();
}

unsigned int gSelectionGesture::takeBefore() {
	const unsigned int texture = m_before_texture;
	clearBefore();
	return texture;
}

gSelectionGesture::BarRestore gSelectionGesture::takeErase(unsigned int after) {
	if (!after || m_bar_erased || m_damage.empty())
		return {};
	m_bar_erased = true;
	return {after, m_damage};
}

void gSelectionGesture::reset() {
	m_repaint_pending = false;
	m_scene_paint_started = false;
	clearBefore();
	resetDamage();
}

void gSelectionGesture::resetDamage() {
	m_bounds = eRect();
	m_damage = eRect();
	m_bar_erased = false;
	m_dirty = eRect();
}
