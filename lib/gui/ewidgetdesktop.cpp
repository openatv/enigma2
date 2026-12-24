#include <cstdlib>
#include <lib/gui/ewidgetdesktop.h>
#include <lib/gui/ewidget.h>
#include <lib/base/ebase.h>
#include <lib/gdi/grc.h>
#include <algorithm>
#include <cmath>

extern void dumpRegion(const gRegion &region);

void eWidgetDesktop::addRootWidget(eWidget *root)
{
	ASSERT(!root->m_desktop);

	int invert_sense = 0;
		/* buffered mode paints back-to-front, while immediate mode is front-to-back. */
	if (m_comp_mode == cmBuffered)
		invert_sense = 1;

	ePtrList<eWidget>::iterator insert_position = m_root.begin();

	for (;;)
	{
		if ((insert_position == m_root.end()) || (invert_sense ^ (insert_position->m_z_position < root->m_z_position)))
		{
			m_root.insert(insert_position, root);
			break;
		}
		++insert_position;
	}

	root->m_desktop = this;

		/* the creation will be postponed. */
	for (int i = 0; i < MAX_LAYER; ++i)
		root->m_comp_buffer[i] = 0;
}

void eWidgetDesktop::removeRootWidget(eWidget *root)
{
	const bool hardware_immediate = m_comp_mode == cmImmediate && m_screen.m_dc && m_screen.m_dc->isHardwareAccelerated();
	gRegion exposed_region;

	if (hardware_immediate)
	{
		exposed_region = root->m_visible_with_childs;
		if (exposed_region.empty())
			exposed_region = gRegion(eRect(ePoint(0, 0), root->size()));
		exposed_region.moveBy(root->position());
	}

		/* modal roots own a comp buffer even in immediate mode. */
	for (int i = 0; i < MAX_LAYER; ++i)
		removeBufferForWidget(root, i);

	m_root.remove(root);

	if (hardware_immediate)
	{
		recalcClipRegions(0);
		invalidate(exposed_region);
	}
}

int eWidgetDesktop::movedWidget(eWidget *root)
{
	if (m_comp_mode != cmBuffered)
		return -1; /* native move not supported */

	for (int i = 0; i < MAX_LAYER; ++i)
	{
		if (root->m_comp_buffer[i])
			root->m_comp_buffer[i]->m_position = root->position();
//		redrawComposition(0);
	}

	return 0; /* native move ok */
}

// The pixels a root window covers completely, in local space. The windows behind
// show through its rounded corners and their smoothed edge.
gRegion eWidgetDesktop::roundedShape(eWidget *widget) const
{
	const int width = widget->size().width(), height = widget->size().height();
	if (width <= 0 || height <= 0)
		return gRegion();
	const int radius = m_comp_mode == cmImmediate ? widget->getCornerRadius() : 0;
	if (!radius)
		return gRegion(eRect(0, 0, width, height));

	const uint8_t edges = widget->m_cornerRadiusEdges;
	gRegion region;
	const auto addLines = [&](int top, int bottom, int left, int right) {
		if (top >= bottom || left >= right)
			return;
		if (eRect *last = region.rects.empty() ? nullptr : &region.rects.back(); last && last->bottom() == top && last->left() == left && last->right() == right)
			last->setBottom(bottom);
		else
			region.rects.push_back(eRect(left, top, right - left, bottom - top));
		region.extends = region.extends.empty() ? region.rects.back() : (region.extends | region.rects.back());
	};
	// Distance of the pixel centers from the arc's center. The edge is one pixel wide,
	// slightly more with software rendering.
	const float reach = radius - 0.55f;
	const auto inset = [radius, reach](int line) {
		const float dy = radius - line - 0.5f;
		return dy < reach ? std::max(0, (int)std::ceil(radius - 0.5f - std::sqrt(reach * reach - dy * dy))) : radius;
	};
	const auto addCorner = [&](int y, int line, uint8_t left, uint8_t right) {
		addLines(y, y + 1, (edges & left) ? inset(line) : 0, width - ((edges & right) ? inset(line) : 0));
	};
	for (int line = 0; line < radius; ++line)
		addCorner(line, line, gPixmap::RADIUS_TOP_LEFT, gPixmap::RADIUS_TOP_RIGHT);
	addLines(radius, height - radius, 0, width);
	for (int line = radius - 1; line >= 0; --line)
		addCorner(height - 1 - line, line, gPixmap::RADIUS_BOTTOM_LEFT, gPixmap::RADIUS_BOTTOM_RIGHT);
	return region;
}

// Translucent modal windows are painted into their own buffer and blended over the windows behind.
static bool blendsOverWindows(bool modal, bool haveColor, const gRGB &color)
{
	return modal && haveColor && color.a;
}

// Drawing such a window over the moving selection bar keeps its buffer until the move ends.
static bool drawsWindowsOverSelection()
{
	static const bool enabled = [] {
		const char *setting = getenv("E2EGL_SELECTION_BEHIND_POPUPS");
		return !setting || *setting != '0';
	}();
	return enabled;
}

// What hides or tints a root window: the pixels covered completely, and from front to
// back the windows in area that let something behind them show through.
gRegion eWidgetDesktop::windowsInFrontOf(const eWidget *root, const eRect &area, std::vector<gWindowCover> &windows)
{
	gRegion region;
	if (m_comp_mode != cmImmediate)
		return region;
	for (auto i = m_root.begin(); i != m_root.end() && *i != root; ++i)
	{
		if (!(i->m_vis & eWidget::wVisShow))
			continue;
		// Only translucent ones tint the whole screen with wfModalFull.
		const bool blends = blendsOverWindows(i->isModal(), i->m_have_background_color, i->m_background_color);
		const eRect rect = blends && i->isModal() == 2 ? eRect(ePoint(0, 0), m_screen.m_screen_size) : eRect(i->position(), i->size());
		if (!rect.intersects(area))
			continue;
		gWindowCover window;
		window.rect = rect;
		if (blends)
		{
			if (const eWidgetDesktopCompBuffer *comp = i->m_comp_buffer[0]; drawsWindowsOverSelection() && comp && comp->m_screen_size == rect.size())
			{
				comp->m_dc->getPixmap(window.picture);
				windows.push_back(window);
			}
			else
				region |= rect;
			continue;
		}
		gRegion shape = roundedShape(*i);
		shape.moveBy(rect.topLeft());
		region |= shape;
		if (i->getCornerRadius())
		{
			window.color = i->m_have_background_color ? i->m_background_color : gRGB(0, 0, 0);
			if (i->m_gradient_set)
			{
				window.gradient = i->m_gradient_colors;
				window.gradient_orientation = i->m_gradient_direction;
			}
			window.radius = i->getCornerRadius();
			window.radius_edges = i->m_cornerRadiusEdges;
			windows.push_back(window);
		}
	}
	return region;
}

void eWidgetDesktop::calcWidgetClipRegion(eWidget *widget, gRegion &parent_visible, bool parent)
{
	const bool propagate_child_occlusion = parent && widget->isTransparent() && m_comp_mode == cmImmediate && m_screen.m_dc && m_screen.m_dc->isHardwareAccelerated();

		/* start with our clip region, clipped with the parent's */
	if (widget->m_vis & eWidget::wVisShow)
	{
		widget->m_visible_region = widget->m_clip_region;
		widget->m_visible_region.moveBy(widget->position());
		widget->m_visible_region &= parent_visible; // in parent space!

		if (!widget->isTransparent() && !widget->isModal() && (!widget->m_gradient_alphablend || parent) && (widget->m_cornerRadius == 0 || parent) && (!widget->m_alphaBlend || parent))
		{
				/* remove everything this widget will contain from parent's visible list, unless widget is transparent. */
			if (parent && widget->m_cornerRadius)
			{
				gRegion covered = roundedShape(widget);
				covered.moveBy(widget->position());
				parent_visible -= covered & widget->m_visible_region;
			}
			else
				parent_visible -= widget->m_visible_region; // will remove child regions too!
		}

			/* now prepare for recursing to childs */
		widget->m_visible_region.moveBy(-widget->position());            // now in local space
	} else
		widget->m_visible_region = gRegion();

	widget->m_visible_with_childs = widget->m_visible_region;

			/* add childs in reverse (Z) order - we're going from front-to-bottom here. */
	ePtrList<eWidget>::iterator i(widget->m_childs.end());

	for (;;)
	{
		if (i != widget->m_childs.end())
		{
			if (i->m_vis & eWidget::wVisShow)
			{
				calcWidgetClipRegion(*i, widget->m_visible_region, false);
				if (propagate_child_occlusion && !i->isTransparent() && !i->m_gradient_alphablend && i->m_cornerRadius == 0 && !i->m_alphaBlend)
				{
					gRegion child_opaque = i->m_visible_with_childs;
					child_opaque.moveBy(widget->position() + i->position());
					parent_visible -= child_opaque;
				}
			}
			else
				clearVisibility(*i);
		}
		if (i == widget->m_childs.begin())
			break;
		--i;
	}
}

void eWidgetDesktop::recalcClipRegions(eWidget *root)
{
	if (m_comp_mode == cmImmediate)
	{
		gRegion background_before = m_screen.m_background_region;

		m_screen.m_background_region = gRegion(eRect(ePoint(0, 0), m_screen.m_screen_size));

		for (ePtrList<eWidget>::iterator i(m_root.begin()); i != m_root.end(); ++i)
		{
			if (!(i->m_vis & eWidget::wVisShow))
			{
					/* invalidate the area this window occupied. for
					   modal windows this is required: they never
					   subtracted from the background region, so the
					   background diff below won't cover them. */
				gRegion lost = i->m_visible_with_childs;
				lost.moveBy(i->position());
				invalidate(lost);
				clearVisibility(i);
				for (int l = 0; l < MAX_LAYER; ++l)
					removeBufferForWidget(i, l);
				continue;
			}

			gRegion visible_before = i->m_visible_with_childs;

			calcWidgetClipRegion(*i, m_screen.m_background_region);

			gRegion redraw = (i->m_visible_with_childs - visible_before) | (visible_before - i->m_visible_with_childs);

			redraw.moveBy(i->position());

			invalidate(redraw);
		}

		gRegion redraw = (background_before - m_screen.m_background_region) | (m_screen.m_background_region - background_before);
		invalidate(redraw);
	} else if (m_comp_mode == cmBuffered)
	{
		if (!(root->m_vis & eWidget::wVisShow))
		{
			clearVisibility(root);
			for (int i = 0; i < MAX_LAYER; ++i)
				removeBufferForWidget(root, i);
			return;
		}

		for (int i = 0; i < MAX_LAYER; ++i)
		{
			eWidgetDesktopCompBuffer *comp = root->m_comp_buffer[i];

					/* TODO: layers might not be required to have the screen size, for memory reasons. */
			if ((i == 0 && !comp) || (comp && (root->size() != comp->m_screen_size)))
				createBufferForWidget(root, 0);

			comp = root->m_comp_buffer[i]; /* it might have changed. */

			if (!comp)
				continue;  /* WAIT, don't we need to invalidate,whatever */

					/* CHECKME: don't we need to recalculate everything? after all, our buffer has changed and is likely to be cleared */
		 	gRegion visible_before = root->m_visible_with_childs;

			comp->m_background_region = gRegion(eRect(comp->m_position, comp->m_screen_size));

			gRegion visible_new = root->m_visible_with_childs - visible_before;
			gRegion visible_lost = visible_before - root->m_visible_with_childs;
			visible_new.moveBy(root->position());
			visible_lost.moveBy(root->position());

			invalidate(visible_new, root, i);
			invalidate(visible_lost, root, i);

			calcWidgetClipRegion(root, comp->m_background_region);
		}
	}
}

void eWidgetDesktop::invalidateWidgetLayer(const gRegion &region, const eWidget *widget, int layer)
{
	if (m_comp_mode == cmImmediate)
	{
		invalidate(region);
		return;
	}
	eWidgetDesktopCompBuffer *comp = widget->m_comp_buffer[layer];
	if (comp)
		comp->m_dirty_region |= region;
}

void eWidgetDesktop::invalidateWidget(const gRegion &region, const eWidget *widget, int layer)
{
	if (m_comp_mode == cmImmediate)
	{
		invalidate(region);
		return;
	}

	if (!(widget->m_vis & eWidget::wVisShow))
		return;

	gRegion mregion = region;
	if (layer == -1)
		for (int layer = 0; layer < MAX_LAYER; ++layer)
			invalidateWidgetLayer(mregion, widget, layer);
	else
		invalidateWidgetLayer(mregion, widget, layer);
}

void eWidgetDesktop::invalidate(const gRegion &region, const eWidget *widget, int layer)
{
	if (region.empty())
		return;

	if (m_timer && !m_require_redraw)
		m_timer->start(0, 1); // start singleshot redraw timer

	m_require_redraw = 1;

	if (m_comp_mode == cmImmediate)
	{
			/* in immediate mode, we don't care for widget and layer, we use the topmost. */
		m_screen.m_dirty_region |= region;
	} else
	{
		if (!widget)
			for (ePtrList<eWidget>::iterator i(m_root.begin()); i != m_root.end(); ++i)
				invalidateWidget(region, i);
		else
			invalidateWidget(region, widget, layer);
	}
}

void eWidgetDesktop::setBackgroundColor(eWidgetDesktopCompBuffer *comp, gRGB col)
{
	comp->m_background_color = col;

		/* if there's something visible from the background, redraw it with the new color. */
	if (comp->m_dc && comp->m_background_region.valid() && !comp->m_background_region.empty())
	{
			/* todo: split out "setBackgroundColor / clear"... maybe? */
		gPainter painter(comp->m_dc);
		painter.resetClip(comp->m_background_region);
		painter.setBackgroundColor(comp->m_background_color);
		painter.clear();
	}
}

void eWidgetDesktop::setBackgroundColor(gRGB col)
{
	setBackgroundColor(&m_screen, col);

	if (m_comp_mode == cmBuffered)
		for (ePtrList<eWidget>::iterator i(m_root.begin()); i != m_root.end(); ++i)
		{
			for (int l = 0; l < MAX_LAYER; ++l)
				if (i->m_comp_buffer[l])
					setBackgroundColor(i->m_comp_buffer[l], l ? gRGB(0, 0, 0, 0) : col); /* all layers above 0 will have a transparent background */
		}
}

void eWidgetDesktop::setPalette(gPixmap &pm)
{
//	if (m_comp_mode == cmImmediate)
	{
		ASSERT(m_screen.m_dc);
		gPainter painter(m_screen.m_dc);
		painter.setPalette(&pm);
	}

	if (m_comp_mode == cmBuffered)
	{
		for (ePtrList<eWidget>::iterator i(m_root.begin()); i != m_root.end(); ++i)
		{
			for (int l = 0; l < MAX_LAYER; ++l)
			{
				if (!i->m_comp_buffer[l])
					continue;
				ASSERT(i->m_comp_buffer[l]->m_dc);
				gPainter painter(i->m_comp_buffer[l]->m_dc);
				painter.setPalette(&pm);
			}
		}
	}
}

void eWidgetDesktop::paintBackground(eWidgetDesktopCompBuffer *comp)
{
	if (!comp)
		return;

	comp->m_dirty_region &= comp->m_background_region;

	gPainter painter(comp->m_dc);

	painter.resetClip(comp->m_dirty_region);
	painter.setBackgroundColor(comp->m_background_color);
	painter.clear();

	comp->m_dirty_region = gRegion();
}


void eWidgetDesktop::paintLayer(eWidget *widget, int layer)
{
	eWidgetDesktopCompBuffer *comp = (m_comp_mode == cmImmediate) ? &m_screen : widget->m_comp_buffer[layer];
	if (m_comp_mode == cmImmediate)
		ASSERT(layer == 0);
	if (!comp)
		return;
	gPainter painter(comp->m_dc);
	painter.moveOffset(-comp->m_position);
	if (widget->m_cornerRadius > 0 || widget->m_gradient_set || widget->m_alphaBlend)
	{
		// Only what the widget covers: the windows behind it are painted already.
		gRegion own = widget->m_visible_with_childs & roundedShape(widget);
		own.moveBy(widget->position());
		painter.resetClip(comp->m_dirty_region & own);
		painter.setBackgroundColor(gRGB(0, 0, 0, 0xFF));
		painter.clear();
	}
	widget->doPaint(painter, comp->m_dirty_region, layer);
	painter.resetOffset();
}

void eWidgetDesktop::paintModalIm(eWidget *widget)
{
		/* immediate mode only: render a modal root window into its
		   own composition buffer and alpha-blend it onto the screen,
		   so (semi-)transparent modal windows blend with the window
		   content painted below them instead of overwriting it. */
	bool fullscreen = widget->isModal() == 2;
	eRect bbox = fullscreen ? eRect(ePoint(0, 0), m_screen.m_screen_size) : eRect(widget->position(), widget->size());
	gRegion abs_region = gRegion(bbox);
	gRegion dirty = m_screen.m_dirty_region & abs_region;

	eWidgetDesktopCompBuffer *comp = widget->m_comp_buffer[0];
	if (!comp || (bbox.size() != comp->m_screen_size))
	{
		createBufferForWidget(widget, 0, fullscreen ? &bbox : 0);
		comp = widget->m_comp_buffer[0];
		dirty = abs_region; /* fresh buffer: render everything */
	}
	if (dirty.empty())
		return;
	comp->m_position = bbox.topLeft();

	{
		gPainter painter(comp->m_dc);
		painter.moveOffset(-comp->m_position);
		painter.resetClip(dirty);
		if (fullscreen)
		{
			/* flood the whole screen with the modal's background
			   (or gradient) first, the widget then paints over its own area. */
			if (widget->isGradientSet())
			{
				painter.setGradient(widget->m_gradient_colors, widget->m_gradient_direction, widget->m_gradient_alphablend);
				painter.drawRectangle(eRect(ePoint(0, 0), bbox.size()));
			}
			else
			{
				painter.setBackgroundColor(widget->m_background_color);
				painter.clear();
			}
		}
		else
		{
			/* clear to fully transparent, so the widget's own
			   (possibly translucent) background keeps its alpha. */
			painter.setBackgroundColor(gRGB(0, 0, 0, 0xFF));
			painter.clear();
		}
		widget->doPaint(painter, dirty, 0);
		painter.resetOffset();
	}

	ePtr<gPixmap> pm;
	comp->m_dc->getPixmap(pm);
	gPainter painter(m_screen.m_dc);
	painter.resetClip(dirty);
	painter.blit(pm, comp->m_position, eRect(), gPixmap::blitAlphaBlend);
}

void eWidgetDesktop::paint()
{
	m_require_redraw = 0;

	if (m_comp_mode == cmImmediate)
	{
			/* paint the background first, then the root windows from
			   back to front. this way, non-occluding (modal) windows
			   composite over the windows below them. for regular
			   (mutually disjoint) windows the order doesn't matter. */
		gRegion dirty = m_screen.m_dirty_region;
		paintBackground(&m_screen);
		m_screen.m_dirty_region = dirty;

		ePtrList<eWidget>::iterator i(m_root.end());
		for (;;)
		{
			if (i != m_root.end())
			{
				if (i->m_vis & eWidget::wVisShow)
				{
						/* modal windows with a translucent background
						   color (alpha != 0) are rendered buffered and
						   alpha-blended over the windows below; opaque
						   modal windows paint directly, they cover the
						   content below anyway. */
					if (blendsOverWindows(i->isModal(), i->m_have_background_color, i->m_background_color))
						paintModalIm(i);
					else
						paintLayer(i, 0);
				}
			}
			if (i == m_root.begin())
				break;
			--i;
		}

		m_screen.m_dirty_region = gRegion();

		gPainter painter(m_screen.m_dc);
		painter.flush();
		return;
	}

	if (m_comp_mode == cmImmediate && m_screen.m_dc && m_screen.m_dc->isHardwareAccelerated() && !m_screen.m_dirty_region.empty())
	{
		gPainter painter(m_screen.m_dc);
		painter.resetClip(m_screen.m_dirty_region);
		painter.setBackgroundColor(gRGB(0, 0, 0, 0xFF));
		painter.clear();
	}

		/* walk all root windows. */
	for (ePtrList<eWidget>::iterator i(m_root.begin()); i != m_root.end(); ++i)
	{

		if (!(i->m_vis & eWidget::wVisShow))
			continue;

		for (int l = 0; l < MAX_LAYER; ++l)
		{
			paintLayer(i, l);
			paintBackground(i->m_comp_buffer[l]);
		}
	}

	if (m_comp_mode == cmBuffered)
	{
//		redrawComposition(0);
	}
}

void eWidgetDesktop::setDC(gDC *dc)
{
	m_screen.m_dc = dc;
	if (m_comp_mode == cmBuffered)
		redrawComposition(1);
}

void eWidgetDesktop::setRedrawTask(eMainloop &ml)
{
	if (m_mainloop)
	{
		m_timer = 0;
		m_mainloop = 0;
	}
	m_mainloop = &ml;
	m_timer = eTimer::create(m_mainloop);
	CONNECT(m_timer->timeout, eWidgetDesktop::paint);

	if (m_require_redraw)
		m_timer->start(0, 1);
}

void eWidgetDesktop::makeCompatiblePixmap(ePtr<gPixmap> &pm)
{
	makeCompatiblePixmap(*(pm.operator->()));
}

void eWidgetDesktop::makeCompatiblePixmap(gPixmap &pm)
{
	if (m_comp_mode != cmImmediate)
		return;

//	eDebug("[widgetDesktop] make compatible pixmap of %p", &pm);
	if (!m_screen.m_dc)
	{
		eWarning("[eWidgetDesktop] no DC to make pixmap compatible with!");
		return;
	}
	// True-color, and the render thread swaps this DC's pixmap for snapshots.
	if (m_screen.m_dc->isHardwareAccelerated())
		return;

	ePtr<gPixmap> target_pixmap;
	m_screen.m_dc->getPixmap(target_pixmap);

	if (!target_pixmap) {
		eDebug("[eWidgetDesktop] no target pixmap! assuming bpp > 8 for accelerated graphics.");
		return;
	}

	if (target_pixmap->surface && target_pixmap->surface->bpp > 8)
		return;

	ePtr<gDC> pixmap_dc = new gDC(&pm);
	gPainter pixmap_painter(pixmap_dc);

	pixmap_painter.mergePalette(target_pixmap);
}

void eWidgetDesktop::setCompositionMode(int mode)
{
	m_comp_mode = mode;

	if (mode == cmBuffered)
		for (ePtrList<eWidget>::iterator i(m_root.begin()); i != m_root.end(); ++i)
			createBufferForWidget(*i, 0);
	else
		for (ePtrList<eWidget>::iterator i(m_root.begin()); i != m_root.end(); ++i)
			for (int l = 0; l < MAX_LAYER; ++l)
				removeBufferForWidget(*i, l);
}

eWidgetDesktop::eWidgetDesktop(eSize size):
	m_mainloop(0),
	m_require_redraw(0),
	m_style_id(0),
	m_margins(0,0,0,0)
{
	m_screen.m_dirty_region = gRegion(eRect(ePoint(0, 0), size));
	m_screen.m_screen_size = size;

	CONNECT(gRC::getInstance()->notify, eWidgetDesktop::notify);
	setCompositionMode(cmImmediate);
}

eWidgetDesktop::~eWidgetDesktop()
{
		/* tell registered root windows that they no longer have a desktop. */
	for (ePtrList<eWidget>::iterator i(m_root.begin()); i != m_root.end(); )
	{
		i->m_desktop = 0;
		i = m_root.erase(i);
	}
		/* destroy all buffers */
	setCompositionMode(-1);
}

void eWidgetDesktop::createBufferForWidget(eWidget *widget, int layer, const eRect *bboxOverride)
{
	removeBufferForWidget(widget, layer);

	eWidgetDesktopCompBuffer *comp = widget->m_comp_buffer[layer] = new eWidgetDesktopCompBuffer;

	eRect bbox = bboxOverride ? *bboxOverride : eRect(widget->position(), widget->size());

	eDebug("[eWidgetDesktop] create buffer for widget layer %d, %d x %d\n", layer, bbox.width(), bbox.height());
	comp->m_position = bbox.topLeft();
	comp->m_dirty_region = gRegion(eRect(ePoint(0, 0), bbox.size()));
	comp->m_screen_size = bbox.size();
		/* TODO: configurable bit depth. */

		/* Clone the screen palette when it has one. GLES screen pixmaps are
		 * true-color surfaces and therefore do not carry a CLUT, and the
		 * render thread swaps their DC's pixmap for snapshots. */
	ePtr<gPixmap> pm = new gPixmap(comp->m_screen_size, 32, 1), pm_screen;
	if (!m_screen.m_dc->isHardwareAccelerated())
		m_screen.m_dc->getPixmap(pm_screen);
	if (pm_screen && pm_screen->surface && pm_screen->surface->clut.data && pm_screen->surface->clut.colors > 0)
	{
		const int colors = std::min(pm_screen->surface->clut.colors, 256);
		pm->surface->clut.data = new gRGB[colors];
		pm->surface->clut.colors = colors;
		pm->surface->clut.start = pm_screen->surface->clut.start;
		memcpy(static_cast<void*>(pm->surface->clut.data), pm_screen->surface->clut.data, colors * sizeof(gRGB));
	}

	comp->m_dc = new gDC(pm);
}

void eWidgetDesktop::removeBufferForWidget(eWidget *widget, int layer)
{
	if (widget->m_comp_buffer[layer])
	{
		delete widget->m_comp_buffer[layer];
		widget->m_comp_buffer[layer] = 0;
	}
}

void eWidgetDesktop::redrawComposition(int notified)
{
	if (m_comp_mode != cmBuffered)
		return;

	ASSERT(m_screen.m_dc);

	gPainter p(m_screen.m_dc);
	p.resetClip(eRect(ePoint(0, 0), m_screen.m_screen_size));
	p.setBackgroundColor(m_screen.m_background_color);
	p.clear();

	for (ePtrList<eWidget>::iterator i(m_root.begin()); i != m_root.end(); ++i)
	{
		if (!i->isVisible())
			continue;
		for (int layer = 0; layer < MAX_LAYER; ++layer)
		{
			ePtr<gPixmap> pm;
			if (!i->m_comp_buffer[layer])
				continue;
			i->m_comp_buffer[layer]->m_dc->getPixmap(pm);
			p.blit(pm, i->m_comp_buffer[layer]->m_position, eRect(), gPixmap::blitAlphaBlend);
		}
	}

		// flip activates on next vsync.
	p.flip();
	p.waitVSync();

	if (notified)
		p.notify();

	for (ePtrList<eWidget>::iterator i(m_root.begin()); i != m_root.end(); ++i)
		if (i->m_animation.m_active)
			i->m_animation.tick(1);
}

void eWidgetDesktop::notify()
{
	redrawComposition(1);
}

void eWidgetDesktop::clearVisibility(eWidget *widget)
{
	widget->m_visible_with_childs = gRegion();
	for (ePtrList<eWidget>::iterator i(widget->m_childs.begin()); i != widget->m_childs.end(); ++i)
		clearVisibility(*i);
}

void eWidgetDesktop::resize(eSize size)
{
	m_screen.m_dirty_region = gRegion(eRect(ePoint(0, 0), size));
	m_screen.m_screen_size = size;
}

bool eWidgetDesktop::supportsShowHideAnimations() const
{
	return m_screen.m_dc && m_screen.m_dc->supportsShowHideAnimations();
}

void eWidgetDesktop::sendShow(ePoint point, eSize size, int animation, int durationMs)
{
	if(m_style_id!=0)
		return;

	gPainter painter(m_screen.m_dc);
	painter.sendShow(point, size, animation, durationMs);
}

void eWidgetDesktop::sendHide(ePoint point, eSize size, int animation, int durationMs)
{
	if(m_style_id!=0)
		return;

	gPainter painter(m_screen.m_dc);
	painter.sendHide(point, size, animation, durationMs);
}

void eWidgetDesktop::sendWindowAnimation(const gAnimationWindowSpec& window, gAnimationToken completion) const
{
	if (!supportsShowHideAnimations()) {
		completion->done = true;
		return;
	}
	gPainter painter(m_screen.m_dc);
	painter.sendWindowAnimation(window, completion);
}

eRect eWidgetDesktop::bounds() const
{
	const eSize size = m_screen.m_screen_size;
	return eRect(
			m_margins.left(),
			m_margins.top(),
			size.width() - m_margins.left() - m_margins.right(), // width
			size.height() - m_margins.top() - m_margins.bottom() // height
		);
}

ePtr<gDC> eWidgetDesktop::createSnapshotDC(const eSize& size, ePtr<gPixmap>& image) const {
	if (m_screen.m_dc)
		return m_screen.m_dc->createSnapshotDC(size, image);
	image = new gPixmap(size, 32, gPixmap::accelAlways);
	return new gDC(image);
}
