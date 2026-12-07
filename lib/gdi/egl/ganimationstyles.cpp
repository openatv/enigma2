#include <lib/gdi/egl/ganimationstyles.h>

#include <algorithm>

static float animationClamp(float value, float min_value, float max_value) {
	return std::max(min_value, std::min(max_value, value));
}

static void applySimpleZoom(gWindowAnimationParams& p) {
	p.scale_x = p.scale_y = 0.86f + 0.14f * p.progress;
}

static void applyGrowDrop(gWindowAnimationParams& p) {
	p.y -= p.hidden * p.h * 0.30f;
	p.scale_y = 0.68f + 0.32f * p.progress;
	p.anchor_y = 0.0f;
}

static void applyGrowFromLeft(gWindowAnimationParams& p) {
	p.x -= p.hidden * p.w * 0.20f;
	p.scale_x = 0.68f + 0.32f * p.progress;
	p.anchor_x = 0.0f;
}

static void applyExtrudeFromLeft(gWindowAnimationParams& p) {
	p.scale_x = 0.08f + 0.92f * p.progress;
	p.anchor_x = 0.0f;
	p.alpha = 1.0f;
}

static void applyPopup(gWindowAnimationParams& p) {
	p.scale_x = p.scale_y = 0.72f + 0.28f * p.progress;
}

static void applySlideDrop(gWindowAnimationParams& p) {
	p.y -= p.hidden * p.h;
	p.alpha = 1.0f;
}

static void applySlideFromLeft(gWindowAnimationParams& p) {
	p.x -= p.hidden * p.w;
	p.alpha = 1.0f;
}

static void applySlideLeftToRight(gWindowAnimationParams& p) {
	p.x = -p.w + p.progress * ((float)p.source->x() + p.w);
	p.alpha = 1.0f;
}

static void applySlideRightToLeft(gWindowAnimationParams& p) {
	p.x = p.screen_w - p.progress * (p.screen_w - (float)p.source->x());
	p.alpha = 1.0f;
}

static void applySlideTopToBottom(gWindowAnimationParams& p) {
	p.y = -p.h + p.progress * ((float)p.source->y() + p.h);
	p.alpha = 1.0f;
}

static void applyZoomFromLeft(gWindowAnimationParams& p) {
	p.scale_x = p.scale_y = 0.74f + 0.26f * p.progress;
	p.anchor_x = 0.0f;
}

static void applyZoomFromRight(gWindowAnimationParams& p) {
	p.scale_x = p.scale_y = 0.74f + 0.26f * p.progress;
	p.anchor_x = 1.0f;
}

static void applyBasisAnimation(gWindowAnimationParams& p) {
	if (p.bottom_panel) {
		p.y += p.hidden * std::min(p.h, p.screen_h * 0.16f);
	} else if (p.top_panel) {
		p.y -= p.hidden * std::min(p.h, p.screen_h * 0.12f);
	} else if (p.left_panel && !p.large_window) {
		p.x -= p.hidden * std::min(p.w, p.screen_w * 0.14f);
	} else if (p.right_panel && !p.large_window) {
		p.x += p.hidden * std::min(p.w, p.screen_w * 0.14f);
	} else if (p.small_dialog) {
		p.scale_x = p.scale_y = 0.88f + 0.12f * p.progress;
		p.y += p.hidden * p.screen_h * 0.015f;
	} else {
		p.scale_x = p.scale_y = 0.98f + 0.02f * p.progress;
	}
}

static void applyModernAdaptive(gWindowAnimationParams& p) {
	if (p.bottom_panel) {
		p.y += p.hidden * std::min(p.h, p.screen_h * 0.24f);
		p.alpha = 0.18f + 0.82f * p.progress;
	} else if (p.top_panel) {
		p.y -= p.hidden * std::min(p.h, p.screen_h * 0.18f);
		p.alpha = 0.18f + 0.82f * p.progress;
	} else if (p.left_panel && !p.large_window) {
		p.x -= p.hidden * std::min(p.w, p.screen_w * 0.22f);
		p.alpha = 0.20f + 0.80f * p.progress;
	} else if (p.right_panel && !p.large_window) {
		p.x += p.hidden * std::min(p.w, p.screen_w * 0.22f);
		p.alpha = 0.20f + 0.80f * p.progress;
	} else if (p.small_dialog) {
		p.scale_x = p.scale_y = 0.82f + 0.18f * p.progress;
		p.y += p.hidden * p.screen_h * 0.025f;
		p.alpha = 0.18f + 0.82f * p.progress;
	} else if (p.large_window) {
		p.scale_x = p.scale_y = 0.985f + 0.015f * p.progress;
		p.alpha = 0.35f + 0.65f * p.progress;
	} else {
		p.scale_x = p.scale_y = 0.94f + 0.06f * p.progress;
		p.alpha = 0.28f + 0.72f * p.progress;
	}
}

static void applyFadeInOut(gWindowAnimationParams& p) {
	p.alpha = animationClamp(p.progress * 1.35f, 0.0f, 1.0f);
}

static void applyDialogPop(gWindowAnimationParams& p) {
	p.scale_x = p.scale_y = 0.78f + 0.22f * p.progress;
	p.y += p.hidden * std::min(p.h * 0.12f, p.screen_h * 0.035f);
	p.alpha = 0.16f + 0.84f * p.progress;
}

static void applyToastSlide(gWindowAnimationParams& p) {
	if (p.source->top() < (int)(p.screen_h * 0.5f))
		p.y -= p.hidden * std::min(p.h, p.screen_h * 0.20f);
	else
		p.y += p.hidden * std::min(p.h, p.screen_h * 0.20f);
	p.alpha = 0.12f + 0.88f * p.progress;
}

static void applySideSheet(gWindowAnimationParams& p) {
	if (p.source->x() + p.source->width() / 2 < (int)(p.screen_w * 0.5f)) {
		p.x -= p.hidden * std::min(p.w, p.screen_w * 0.28f);
		p.anchor_x = 0.0f;
	} else {
		p.x += p.hidden * std::min(p.w, p.screen_w * 0.28f);
		p.anchor_x = 1.0f;
	}
	p.alpha = 0.18f + 0.82f * p.progress;
}

static void applyZoomAndFade(gWindowAnimationParams& p) {
	p.scale_x = p.scale_y = 0.72f + 0.28f * p.progress;
	p.alpha = 0.12f + 0.88f * p.progress;
}

// Enter from below the screen; hide along exactly the reverse path.
static void applyEnterFromBelow(gWindowAnimationParams& p) {
	p.y = p.screen_h - p.progress * (p.screen_h - p.source->top());
	p.alpha = 1.0f;
}

static void applyEnterFromBelowWithFade(gWindowAnimationParams& p) {
	p.y = p.screen_h - p.progress * (p.screen_h - p.source->top());
	p.alpha = p.progress;
}

static const gWindowAnimationPreset s_presets[] = {
	{ nullptr,                     false, false, false }, // 0
	{ nullptr,                     false, false, false }, // 1
	{ applySimpleZoom,              false, false, false }, // 2
	{ applyGrowDrop,                false, false, false }, // 3
	{ applyGrowFromLeft,            false, false, false }, // 4
	{ applyExtrudeFromLeft,         false, false, false }, // 5
	{ applyPopup,                   false, false, false }, // 6
	{ applySlideDrop,               false, false, false }, // 7
	{ applySlideFromLeft,           false, false, false }, // 8
	{ applySlideLeftToRight,        false, false, false }, // 9
	{ applySlideRightToLeft,        false, false, false }, // 10
	{ applySlideTopToBottom,        false, false, false }, // 11
	{ applyZoomFromLeft,            false, false, false }, // 12
	{ applyZoomFromRight,           false, false, false }, // 13
	{ nullptr,                     false, true,  false }, // 14
	{ applyBasisAnimation,          false, false, false }, // 15
	{ applyModernAdaptive,          false, false, false }, // 16
	{ applyFadeInOut,               true,  false, true  }, // 17
	{ applyDialogPop,               false, false, false }, // 18
	{ applyToastSlide,              false, false, false }, // 19
	{ applySideSheet,               false, false, false }, // 20
	{ applyZoomAndFade,             false, false, false }, // 21
	{ applyEnterFromBelow,          true,  false, true  }, // 22
	{ applyEnterFromBelowWithFade,  true,  false, true  }, // 23
};

static_assert(sizeof(s_presets) / sizeof(s_presets[0]) == gWindowAnimationPresetCount, "window animation preset table must cover every id");

const gWindowAnimationPreset& windowAnimationPreset(int id) {
	if (id < 0 || id >= gWindowAnimationPresetCount)
		return s_presets[0];
	return s_presets[id];
}

bool windowAnimationIsCompact(int id) {
	return windowAnimationPreset(id).compact_eligible;
}

bool windowAnimationIsStriped(int id) {
	return windowAnimationPreset(id).striped;
}

bool windowAnimationIsLive(int id) {
	return windowAnimationPreset(id).live;
}
