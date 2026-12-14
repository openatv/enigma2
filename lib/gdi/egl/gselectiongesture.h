#ifndef __lib_gdi_egl_gselectiongesture_h
#define __lib_gdi_egl_gselectiongesture_h

#include <lib/gdi/egl/gselectionanimation.h>
#include <lib/gdi/grc.h>

// Selection gesture state across paint cycles. No GL; gEGLDC does the copies.
class gSelectionGesture {
public:
	// Newest spec of the cycle, run at flush; a superseded spec completes its token.
	void queue(gSelectionSpec spec, gAnimationToken completion);
	bool hasPending() const { return m_pending; }
	const eRect& pendingBounds() const { return m_pending_spec.bounds; }
	bool takePending(gSelectionSpec& spec, gAnimationToken& completion);
	void dropPending();
	// Source 0 (a cancel without a source) matches any list.
	void dropPending(unsigned long long source);
	static bool cancelEnds(unsigned long long source, const gSelectionAnimation* running) {
		return !source || (running && running->source() == source);
	}

	// Frames pause from a cycle's first draw until its flush.
	void markRepaint() { m_repaint_pending = true; }
	void clearRepaint() { m_repaint_pending = false; }
	bool repaintPending() const { return m_repaint_pending; }
	// Another window drew over the list: no gesture for the rest of the cycle.
	void interruptCycle() { dropPending(); m_interrupted = true; }
	bool interrupted() const { return m_interrupted; }
	void endCycle();

	// Only the first draw sees the complete pre-paint scene.
	bool needsBeforeCapture() {
		const bool capture = !m_scene_paint_started && !beforeReady();
		m_scene_paint_started = true;
		return capture;
	}

	// Scene FBO: before-frame from the previous spec flush.
	void setBefore(unsigned int texture) { m_before_texture = texture; m_before_ready = true; }
	void clearBefore() { m_before_texture = 0; m_before_ready = false; }
	bool beforeReady() const { return m_before_ready && m_before_texture; }
	unsigned int takeBefore();

	// Preserved surface: copy bounds, composed damage, repainted area.
	static eRect boundsFor(const eRect& listbox, const eRect& move, const eRect& screen) {
		return listbox.empty() ? screen : (listbox | move) & screen;
	}
	void beginDamage(const eRect& bounds, const eRect& damage) { m_bounds = bounds; m_damage = damage; }
	bool covers(const eRect& bounds) const { return m_bounds.contains(bounds); }
	const eRect& bounds() const { return m_bounds; }
	const eRect& damage() const { return m_damage; }
	void addDamage(const eRect& rect) { m_damage |= rect; }
	void noteDirty(const eRect& painted) { m_dirty |= painted & m_bounds; }
	const eRect& dirty() const { return m_dirty; }
	// Outlives an aborted gesture until the surface is current again.
	struct BarRestore {
		unsigned int texture = 0;
		eRect damage;
	};
	BarRestore takeErase(unsigned int after);

	// Everything but the pending spec.
	void reset();
	void resetDamage();

private:
	bool m_pending = false;
	gSelectionSpec m_pending_spec;
	gAnimationToken m_pending_completion;

	bool m_repaint_pending = false;
	bool m_interrupted = false;
	bool m_scene_paint_started = false;
	bool m_before_ready = false;
	unsigned int m_before_texture = 0;

	eRect m_bounds;
	eRect m_damage;
	bool m_bar_erased = false;
	eRect m_dirty;
};

#endif
