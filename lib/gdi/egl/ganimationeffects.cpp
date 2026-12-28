#include <lib/gdi/egl/ganimationeffects.h>
#include <lib/gdi/egl/gegldc.h>

void WindowEffect::compose(gEGLDC& dc, const gAnimationFrame& frame) const {
	const float visible = show ? frame.progress : 1.0f - frame.progress;
	if (!frame.damage.empty()) {
		dc.drawCopiedFrameTexture(show ? frame.before : frame.after, frame.damage, frame.damage, 1.0f, false);
		dc.drawAnimatedWindowTexture(show ? frame.after : frame.before, source, visible, show, style, corners);
		return;
	}
	const eRect fullFrame(0, 0, dc.m_width, dc.m_height);
	dc.drawCopiedFrameTexture(show ? frame.before : frame.after, fullFrame, fullFrame, 1.0f, false);
	dc.drawAnimatedWindowTexture(show ? frame.after : frame.before, source, visible, show, style, corners);
}

void CompactWindowEffect::compose(gEGLDC& dc, const gAnimationFrame& frame) const {
	const eRect fullFrame(0, 0, dc.m_width, dc.m_height);
	const float visible = show ? frame.progress : 1.0f - frame.progress;
	float alpha = visible;
	const eRect moving = dc.animatedWindowDestRect(source, visible, show, style, &alpha);
	dc.drawCopiedFrameTexture(dc.m_scene_frame_texture, fullFrame, fullFrame, 1.0f, false);
	if (show)
		dc.drawCompactTexture(frame.before, source, source, 1.0f, false);
	dc.drawCompactTexture(show ? frame.after : frame.before, moving, source, alpha, true, corners);
}
