#include <lib/gdi/egl/ganimationeffects.h>
#include <lib/gdi/egl/gegldc.h>

void SelectionBarEffect::compose(gEGLDC& dc, const gAnimationFrame& frame) const {
	const eRect fullFrame(0, 0, dc.m_width, dc.m_height);
	const eRect moving(from.x() + (int)((to.x() - from.x()) * frame.progress), from.y() + (int)((to.y() - from.y()) * frame.progress), from.width(), from.height());
	// Outside the damage rect the preserved frame already holds this content.
	const eRect base = frame.damage.empty() ? fullFrame : frame.damage;
	dc.drawCopiedFrameTexture(frame.after, base, base, 1.0f, false);
	// The new frame already contains the old row unselected. Restore the
	// destination from the old frame as well, then animate only the focus bar.
	dc.drawCopiedFrameTexture(frame.before, to, to, 1.0f, false);
	dc.drawBar(moving, bar);
	// Inside the old and new row the bar is taken from the frame that shows
	// that row selected, so the row text stays on top of the bar.
	const eRect movingFrom = moving & from;
	const eRect movingTo = moving & to;
	if (!movingFrom.empty())
		dc.drawCopiedFrameTexture(frame.before, movingFrom, movingFrom, 1.0f, false);
	if (!movingTo.empty())
		dc.drawCopiedFrameTexture(frame.after, movingTo, movingTo, 1.0f, false);
}

void WindowEffect::compose(gEGLDC& dc, const gAnimationFrame& frame) const {
	const float visible = show ? frame.progress : 1.0f - frame.progress;
	if (!frame.damage.empty()) {
		dc.drawCopiedFrameTexture(show ? frame.before : frame.after, frame.damage, frame.damage, 1.0f, false);
		dc.drawAnimatedWindowTexture(show ? frame.after : frame.before, source, visible, show, style);
		return;
	}
	const eRect fullFrame(0, 0, dc.m_width, dc.m_height);
	dc.drawCopiedFrameTexture(show ? frame.before : frame.after, fullFrame, fullFrame, 1.0f, false);
	dc.drawAnimatedWindowTexture(show ? frame.after : frame.before, source, visible, show, style);
}

void CompactWindowEffect::compose(gEGLDC& dc, const gAnimationFrame& frame) const {
	const eRect fullFrame(0, 0, dc.m_width, dc.m_height);
	const float visible = show ? frame.progress : 1.0f - frame.progress;
	float alpha = visible;
	const eRect moving = dc.animatedWindowDestRect(source, visible, show, style, &alpha);
	dc.drawCopiedFrameTexture(dc.m_scene_frame_texture, fullFrame, fullFrame, 1.0f, false);
	if (show)
		dc.drawCompactTexture(frame.before, source, 1.0f, false);
	dc.drawCompactTexture(show ? frame.after : frame.before, moving, alpha, true);
}
