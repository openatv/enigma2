#ifndef __lib_gdi_egl_ganimationstyles_h
#define __lib_gdi_egl_ganimationstyles_h

#include <lib/gdi/erect.h>

// Window animation styles 0..23 as data: one transform per preset plus the
// capability flags the renderer needs before it can pick a fast path.

struct gWindowAnimationParams {
	float x = 0, y = 0, w = 0, h = 0;
	float alpha = 0;
	float scale_x = 0, scale_y = 0;
	float anchor_x = 0, anchor_y = 0;
	float progress = 0, hidden = 0;
	const eRect* source = nullptr;
	float screen_w = 0, screen_h = 0;
	bool small_dialog = false, large_window = false, bottom_panel = false, top_panel = false, left_panel = false, right_panel = false;
};

struct gWindowAnimationPreset {
	void (*apply)(gWindowAnimationParams&);
	bool compact_eligible;
	bool striped;
	bool live;           // keeps running while the window repaints
};

constexpr int gWindowAnimationPresetCount = 24; // ids 0..23

const gWindowAnimationPreset& windowAnimationPreset(int id);
bool windowAnimationIsCompact(int id);
bool windowAnimationIsStriped(int id);
bool windowAnimationIsLive(int id);

#endif
