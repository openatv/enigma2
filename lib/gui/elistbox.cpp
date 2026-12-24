/*

Scroll Text Feature of eListBox
Font Scale Feature of eLabel

Copyright (c) 2025-2026 jbleyel

This code may be used commercially. Attribution must be given to the original author.
Licensed under GPLv2.
*/

#include <lib/gui/elistbox.h>
#include <lib/gdi/gmaindc.h>

#include <atomic>
#include <lib/gui/elistboxcontent.h>
#include <lib/gui/eslider.h>
#include <lib/gui/ewindowstyleskinned.h>
#include <lib/actions/action.h>
#include <lib/base/nconfig.h>
#ifdef DREAMNEXTGEN
#include <lib/driver/inputdevicemanager.h>
#endif

eRect eListbox::defaultPadding = eRect(1, 1, 1, 1);
int eListbox::defaultScrollBarWidth = eListbox::DefaultScrollBarWidth;
int eListbox::defaultScrollBarOffset = eListbox::DefaultScrollBarOffset;
int eListbox::defaultScrollBarBorderWidth = eListbox::DefaultScrollBarBorderWidth;
int eListbox::defaultScrollbarRadius = 0;
int eListbox::defaultItemRadius[4] = {0, 0, 0, 0};
uint8_t eListbox::defaultItemRadiusEdges[4] = {0, 0, 0, 0};
uint8_t eListbox::defaultScrollBarScroll = eListbox::DefaultScrollBarScroll;
uint8_t eListbox::defaultScrollBarMode = eListbox::DefaultScrollBarMode;
uint8_t eListbox::defaultScrollbarRadiusEdges = 0;
bool eListbox::defaultWrapAround = eListbox::DefaultWrapAround;
int eListbox::defaultHorizontalAlignment = -1;
int eListbox::defaultVerticalAlignment = -1;

static int listboxMaxItemsForSpace(int space, int item, int spacing, bool reserveOuterSpacing)
{
	if (space <= 0 || item <= 0)
		return 0;
	if (spacing <= 0)
		return space / item;

	int count = reserveOuterSpacing ? space / (item + spacing) : (space + spacing) / (item + spacing);
	if (!count && space >= item)
		count = 1;
	return count;
}


unsigned long long eListbox::newSelectionToken()
{
	static std::atomic<unsigned long long> token{0};
	return ++token;
}

eRect eListbox::itemSelectionRect(int index)
{
	int width = m_style.m_selection_width;
	int height = m_style.m_selection_height;
	// Entries end at the scrollbar. On the left or top its space stays reserved while it is hidden.
	if (m_orientation == orVertical && m_style.m_selection_zoom <= 1.0)
	{
		width -= scrollbarOnLeft() ? m_scrollbar_width + m_scrollbar_offset : getScrollbarListOffset();
	}
	else if (m_orientation == orHorizontal && m_style.m_selection_zoom <= 1.0)
	{
		const bool top = m_scrollbar_mode == showTopOnDemand || m_scrollbar_mode == showTopAlways;
		const int reserved = (m_scrollbar && top) ? m_scrollbar_height + m_scrollbar_offset : getScrollbarListOffset();
		// A fixed item height can already be smaller.
		height = std::min(height, std::max(0, size().height() - reserved));
	}
	return eRect(getItemPostion(index), eSize(width, height));
}

eRect eListbox::selectionRect()
{
	if (!m_content || m_selected < 0 || m_selected >= m_content->size() ||
		(m_orientation == orGrid && m_max_columns <= 0))
		return eRect();
	return itemSelectionRect(m_selected);
}

void eListbox::noteSelectionGeometryChange(const eListboxSelectionGeometry& before)
{
	// Scrolling can change the rows under an unchanged selection rect.
	if (before != selectionGeometry())
		m_selection_paint.invalidateGeometry();
}

eListbox::eListbox(eWidget *parent) : eWidget(parent), m_textPixmap(nullptr)
{
	m_scrollbar_width = eListbox::defaultScrollBarWidth;
	m_scrollbar_height = eListbox::defaultScrollBarWidth; // TODO
	m_scrollbar_offset = eListbox::defaultScrollBarOffset;
	m_scrollbar_border_width = eListbox::defaultScrollBarBorderWidth;
	m_scrollbar_scroll = eListbox::defaultScrollBarScroll;
	m_enabled_wrap_around = eListbox::defaultWrapAround;
	m_scrollbar_mode = eListbox::defaultScrollBarMode;

	memset(static_cast<void *>(&m_style), 0, sizeof(m_style));
	m_style.m_text_padding = eListbox::defaultPadding;
	m_style.m_selection_zoom = 1.0;
	m_style.m_selection_width = m_itemwidth;
	m_style.m_selection_height = m_itemheight;
	m_style.m_scrollbar_radius = eListbox::defaultScrollbarRadius;
	m_style.m_scrollbar_edges = eListbox::defaultScrollbarRadiusEdges;
	m_style.m_separator_size = eRect(1, -1, -1, 1);

	if (eListbox::defaultHorizontalAlignment != -1)
		m_style.m_halign = eListbox::defaultHorizontalAlignment;

	if (eListbox::defaultVerticalAlignment != -1)
		m_style.m_valign = eListbox::defaultVerticalAlignment;

	for (uint8_t x = 0; x < 4; x++)
	{
		m_style.m_gradient_set[x] = false;
		if (eListbox::defaultItemRadius[x] && eListbox::defaultItemRadiusEdges[x])
			setItemCornerRadiusInternal(x, eListbox::defaultItemRadius[x], eListbox::defaultItemRadiusEdges[x]);
		else
			setItemCornerRadiusInternal(x, 0, 0);
	}

	allowNativeKeys(true);

	if (m_scrollbar_mode != showNever)
		setScrollbarMode(m_scrollbar_mode);
}

eListbox::~eListbox()
{
	if (m_content)
		m_content->m_listbox = nullptr;

	if (m_scrollbar)
		delete m_scrollbar;

	allowNativeKeys(false);
	cancelSelectionAnimation();
}

void eListbox::cancelSelectionAnimation()
{
	m_selection_paint.cancelled();
	if (!m_selection_animation_sent)
		return;
	m_selection_animation_sent = false;
	// No further evtPaint to carry the cancel.
	ePtr<gMainDC> dc;
	if (gMainDC::getInstance(dc) || !dc || !gRC::getInstance() || !dc->supportsListboxAnimations())
		return;
	gPainter painter(dc);
	painter.sendListboxAnimationCancel(m_selection_animation_token);
}

void eListbox::setScrollbarMode(uint8_t mode)
{
	if (mode == eListbox::showOnDemandShrink) {
		m_style.is_set.shrink = true;
		mode = eListbox::showOnDemand;
	} else
		m_style.is_set.shrink = false;

	m_scrollbar_mode = mode;
	if (m_scrollbar)
	{
		if (m_scrollbar_mode == showNever)
		{
			delete m_scrollbar;
			m_scrollbar = 0;
		}
	}
	else
	{
		m_scrollbar = new eSlider(this);
		m_scrollbar->setIsScrollbar();
		m_scrollbar->hide();
		m_scrollbar->setBorderWidth(m_scrollbar_border_width);
		m_scrollbar->setOrientation(m_orientation == orHorizontal ? eSlider::orHorizontal : eSlider::orVertical);
		m_scrollbar->setRange(0, 100);
		if (m_scrollbarbackgroundpixmap)
			m_scrollbar->setBackgroundPixmap(m_scrollbarbackgroundpixmap);
		if (m_scrollbarpixmap)
			m_scrollbar->setPixmap(m_scrollbarpixmap);
		if (m_style.is_set.scollbarborder_color)
			m_scrollbar->setBorderColor(m_style.m_scollbarborder_color);
		if (m_style.is_set.scrollbarforeground_color)
			m_scrollbar->setForegroundColor(m_style.m_scrollbarforeground_color);
		if (m_style.is_set.scrollbarbackground_color)
			m_scrollbar->setBackgroundColor(m_style.m_scrollbarbackground_color);
		if (m_style.m_scrollbar_radius)
			m_scrollbar->setCornerRadius(m_style.m_scrollbar_radius, m_style.m_scrollbar_edges);
		if (m_style.is_set.scrollbarforegroundgradient)
			m_scrollbar->setForegroundGradient(m_style.m_scrollbarforegroundgradient_colors, (m_orientation == orHorizontal) ? 2 : 1, false, true);
		if (m_style.is_set.scrollbarbackgroundgradient)
			m_scrollbar->setBackgroundGradient(m_style.m_scrollbarbackgroundgradient_colors, (m_orientation == orHorizontal) ? 2 : 1, false);
	}
}

void eListbox::setScrollbarScroll(uint8_t scroll)
{
	if (m_scrollbar_scroll == scroll)
		return;
	m_scrollbar_scroll = scroll;
	/* both modes use the cache for different values and the slider range differs */
	m_prev_scrollbar_page = -1;
	if (m_content)
	{
		/* recalc the start offset for the current selection right away, with or without scrollbar widget */
		m_content_changed = true;
		moveSelection(justCheck);
	}
	updateScrollBar();
}

void eListbox::setLockFirstRow(bool lock)
{
	if (m_lock_first_row == lock)
		return;
	m_lock_first_row = lock;
	if (m_content)
	{
		m_content->resetClip();
		/* byCenter switches between line and page thumb, drop the stale cache and slider range */
		if (m_scrollbar_scroll == byCenter && m_orientation == orVertical)
		{
			m_prev_scrollbar_page = -1;
			m_content_changed = true;
		}
		moveSelection(justCheck);
		updateScrollBar();
		invalidate();
	}
}

void eListbox::setContent(iListboxContent *content)
{
	const auto before = selectionGeometry();
	// Pending callbacks may keep the old content alive after its widget is gone.
	if (m_content)
		m_content->m_listbox = nullptr;
	m_content = content;
	if (content)
	{
		m_content->setListbox(this);
		recalcSize();
	}
	entryReset();
	noteSelectionGeometryChange(before);
}

void eListbox::allowNativeKeys(bool allow)
{
	if (m_native_keys_bound != allow)
	{
		ePtr<eActionMap> ptr;
		eActionMap::getInstance(ptr);
		if (allow)
			ptr->bindAction("ListboxActions", (int64_t)0, 0, this);
		else
			ptr->unbindAction(this, 0);
		m_native_keys_bound = allow;
	}
}

bool eListbox::atBegin() const
{
	if (m_content && !m_selected)
		return true;
	return false;
}

bool eListbox::atEnd() const
{
	if (m_content && m_content->size() == m_selected + 1)
		return true;
	return false;
}

// Deprecated
void eListbox::moveToEnd()
{
	eWarning("[eListbox] moveToEnd is deprecated. Use moveSelection or goBottom instead.");
	if (!m_content)
		return;
	/* move to last existing one ("end" is already invalid) */
	m_content->cursorEnd();
	m_content->cursorMove(-1);
	/* current selection invisible? */

	int topLeft = m_top;
	int maxItems = m_max_rows;

	if (m_orientation == orHorizontal)
	{
		topLeft = m_left;
		maxItems = m_max_columns;
	}

	if (topLeft + maxItems <= m_content->cursorGet())
	{
		int rest = m_content->size() % maxItems;
		if (rest)
			topLeft = m_content->cursorGet() - rest + 1;
		else
			topLeft = m_content->cursorGet() - maxItems + 1;
		if (topLeft < 0)
			topLeft = 0;
	}

	if (m_orientation == orHorizontal)
		m_left = topLeft;
	else
		m_top = topLeft;
}

void eListbox::moveSelectionTo(int index)
{
	if (m_content)
	{
		m_content->cursorSet(index);
		m_content_changed = true;
		moveSelection(justCheck + 100);
	}
}

void eListbox::setTopIndex(int index)
{
	const auto before = selectionGeometry();
	if (m_content)
	{
		if (m_content->size() > index)
		{
			m_top = index;
			m_content_changed = true;
			moveSelection(justCheck);
		}
	}
	noteSelectionGeometryChange(before);
}

void eListbox::setStartIndex(int offset)
{
	const auto before = selectionGeometry();
	if (!m_content)
		return;
	int maxItems = (m_orientation == orHorizontal) ? m_max_columns : effectiveMaxRows();
	int max = std::max(0, (int)m_content->size() - maxItems);
	int minOffset = (m_lock_first_row && m_orientation == orVertical) ? 1 : 0;
	if (m_scrollbar_scroll == byCenter && m_orientation != orGrid && minOffset == 0)
	{
		/* an empty list is pinned to 0 */
		minOffset = m_content->size() ? -(maxItems / 2) : 0;
		/* a short list needs a negative start offset to stay centered, only an empty list is pinned to 0 */
		max = m_content->size() ? (int)m_content->size() - 1 - maxItems / 2 : 0;
	}
	offset = std::max(minOffset, std::min(offset, max));
	if (m_orientation == orHorizontal)
	{
		if (m_left == offset)
			return;
		m_left = offset;
		m_content->resetClip();
	}
	else
	{
		if (m_top == offset)
			return;
		m_top = offset;
		m_content->resetClip();
	}
	updateScrollBar();
	invalidate();
	noteSelectionGeometryChange(before);
}

int eListbox::getCurrentIndex() const
{
	if (m_content && m_content->cursorValid())
		return m_content->cursorGet();
	return 0;
}

int eListbox::setScrollbarPosition()
{

	int width = size().width();
	int height = size().height();
	int x = xOffset;
	int y = yOffset;

	if (m_scrollbar_length == -1)
	{
		if (m_orientation == orHorizontal)
		{

			if (m_style.m_selection_width != m_itemwidth)
			{
				x += (m_style.m_selection_width - m_itemwidth) / 2;
			}
			if (m_item_alignment & itemHorizontalAlignJustify)
			{
				width -= (x * 2);
			}
			else if (m_x_itemSpace)
			{
				width = m_x_itemSpace;
				if (m_style.m_selection_width != m_itemwidth)
					width -= ((m_style.m_selection_width - m_itemwidth) / 2);
			}
			else
				width -= (xOffset * 2);
		}
		else
		{

			if (m_style.m_selection_height != m_itemheight)
			{
				y += (m_style.m_selection_height - m_itemheight) / 2;
			}

			if (m_item_alignment & itemVerticalAlignJustify)
			{
				height -= (y * 2);
			}
			else if (m_y_itemSpace)
			{
				height = m_y_itemSpace;
				if (m_style.m_selection_height != m_itemheight)
					height -= (m_style.m_selection_height - m_itemheight);
			}
			else
				height -= (yOffset * 2);
		}
	}
	else if (m_scrollbar_length != 0)
	{
		x = 0;
		y = 0;
		if (m_orientation == orHorizontal)
		{
			width = m_scrollbar_length;
		}
		else
		{
			height = m_scrollbar_length;
		}
	}
	else
	{
		x = 0;
		y = 0;
	}

	if (m_scrollbar_mode == showTopAlways || m_scrollbar_mode == showTopOnDemand)
	{
		m_scrollbar->move(ePoint(x, 0));
		m_scrollbar->resize(eSize(width, m_scrollbar_height));
	}
	else if (m_scrollbar_mode == showLeftOnDemand || m_scrollbar_mode == showLeftAlways)
	{
		m_scrollbar->move(ePoint(0, y));
		m_scrollbar->resize(eSize(m_scrollbar_width, height));
	}
	else if (m_orientation == orHorizontal)
	{
		m_scrollbar->move(ePoint(x, height - m_scrollbar_height));
		m_scrollbar->resize(eSize(width, m_scrollbar_height));
	}
	else
	{
		m_scrollbar->move(ePoint(width - m_scrollbar_width, y));
		m_scrollbar->resize(eSize(m_scrollbar_width, height));
	}

	if (m_orientation == orHorizontal)
		return width;
	else
		return height;
}

void eListbox::updateScrollBar()
{
	if (!m_scrollbar || !m_content || m_scrollbar_mode == showNever)
		return;
	/* byCenter only centers horizontal and vertical lists, grid and lockFirstRow fall back to page behavior */
	const bool lineThumb = m_scrollbar_scroll == byLine || (m_scrollbar_scroll == byCenter && m_orientation != orGrid && !(m_lock_first_row && m_orientation == orVertical));
	int entries = m_content->size();
	if ((m_orientation == orGrid) && m_max_columns)
		entries = (m_content->size() + m_max_columns - 1) / m_max_columns;
	bool scrollbarvisible = m_scrollbar->isVisible();
	bool scrollbarvisibleOld = m_scrollbar->isVisible();
	int maxItems = (m_orientation == orHorizontal) ? m_max_columns : effectiveMaxRows();

	if (m_content_changed)
	{
		int width = size().width();
		int height = size().height();

		m_content_changed = false;
		if (m_scrollbar_mode == showTopAlways || m_scrollbar_mode == showTopOnDemand)
		{
			m_content->setSize(eSize(m_itemwidth, std::min(m_itemheight, height - m_scrollbar_height - m_scrollbar_offset)));
			m_scrollbar_calcsize = setScrollbarPosition();
			if (entries > m_max_columns || m_scrollbar_mode == showTopAlways)
			{
				m_scrollbar->show();
				scrollbarvisible = true;
			}
			else
			{
				m_scrollbar->hide();
				scrollbarvisible = false;
			}
		}
		else if (m_scrollbar_mode == showLeftOnDemand || m_scrollbar_mode == showLeftAlways)
		{
			if (m_orientation == orVertical)
				m_content->setSize(eSize(width - m_scrollbar_width - m_scrollbar_offset, m_itemheight));
			else
				m_content->setSize(eSize(m_itemwidth, m_itemheight));

			m_scrollbar_calcsize = setScrollbarPosition();

			if (entries > m_max_rows || m_scrollbar_mode == showLeftAlways)
			{
				m_scrollbar->show();
				scrollbarvisible = true;
			}
			else
			{
				m_scrollbar->hide();
				scrollbarvisible = false;
			}
		}
		else if (entries > ((m_orientation == orHorizontal) ? m_max_columns : m_max_rows) || m_scrollbar_mode == showAlways)
		{
			if (m_orientation == orHorizontal)
			{
				m_content->setSize(eSize(m_itemwidth, std::min(m_itemheight, height - m_scrollbar_height - m_scrollbar_offset)));
			}
			else if (m_orientation == orVertical)
			{
				m_content->setSize(eSize(width - m_scrollbar_width - m_scrollbar_offset, m_itemheight));
			}
			else
			{
				m_content->setSize(eSize(m_itemwidth, m_itemheight));
			}
			m_scrollbar_calcsize = setScrollbarPosition();
			m_scrollbar->show();
			scrollbarvisible = true;
		}
		else
		{
			if (m_orientation == orHorizontal)
				m_content->setSize(eSize(m_itemwidth, std::min(m_itemheight, height)));
			else if (m_orientation == orVertical)
				m_content->setSize(eSize(width, m_itemheight));
			else
				m_content->setSize(eSize(m_itemwidth, m_itemheight));
			m_scrollbar->hide();
			scrollbarvisible = false;
		}

		if (lineThumb)
			m_scrollbar->setRange(0, m_scrollbar_calcsize - (m_scrollbar_border_width * 2));
		else
			m_scrollbar->setRange(0, 100);
	}

	// Don't set Start/End if scollbar not visible or entries/maxItems = 0
	if (maxItems && entries && scrollbarvisible)
	{

		if (lineThumb)
		{

			if (m_prev_scrollbar_page != m_selected)
			{
				m_prev_scrollbar_page = m_selected;
				int start = 0;
				int selected = (m_orientation == orGrid && m_max_columns > 0) ? m_selected / m_max_columns : m_selected;
				int range = m_scrollbar_calcsize - (m_scrollbar_border_width * 2);
				int end = range;
				// calculate thumb only if needed
				if (entries > 1 && entries > maxItems)
				{
					float fthumb = (float)maxItems / (float)entries * range;
					float fsteps = ((float)(range - fthumb) / (float)entries);
					float fstart = (float)selected * fsteps;
					fthumb = (float)range - (fsteps * (float)(entries - 1));
					int visblethumb = fthumb < 4 ? 4 : (int)(fthumb + 0.5);
					start = (int)(fstart + 0.5);
					end = start + visblethumb;
					if (end > range)
					{
						end = range;
						start = range - visblethumb;
					}
				}

				m_scrollbar->setStartEnd(start, end, true);
			}
			if (scrollbarvisible != scrollbarvisibleOld)
				recalcSizeAlignment(scrollbarvisible);
			return;
		}

		int topLeft = (m_orientation == orHorizontal) ? m_left : m_top;
		int curVisiblePage = topLeft / maxItems;

		if (m_prev_scrollbar_page != curVisiblePage)
		{
			m_prev_scrollbar_page = curVisiblePage;
			int pages = entries / maxItems;
			if ((pages * maxItems) < entries)
				++pages;
			int start = (topLeft * 100) / (pages * maxItems);
			int vis = (maxItems * 100 + pages * maxItems - 1) / (pages * maxItems);
			if (vis < 3)
				vis = 3;
			m_scrollbar->setStartEnd(start, start + vis);
		}
	}
	if (scrollbarvisible != scrollbarvisibleOld)
		recalcSizeAlignment(scrollbarvisible);
}

int eListbox::getScrollbarListOffset() const
{
	if (m_orientation == orHorizontal)
		return (m_scrollbar && m_scrollbar->isVisible()) ? m_scrollbar_height + m_scrollbar_offset : 0;
	else
		return (m_scrollbar && m_scrollbar->isVisible()) ? m_scrollbar_width + m_scrollbar_offset : 0;
}

int eListbox::getEntryTop() const
{
	/*
		Please Note! This will currently only work for verticial list box.
		It's only used in eListboxPythonMultiContent::setSelectionClip.
	*/
	if (m_orientation == orHorizontal)
		return (m_selected - m_left) * m_itemwidth;
	else if (m_orientation == orVertical && m_lock_first_row && m_selected == 0)
		return 0;
	else
		return (m_selected - m_top) * m_itemheight;
}

int eListbox::event(int event, void *data, void *data2)
{
	switch (event)
	{
	case evtPaint:
	{
		ePtr<eWindowStyle> style;

		if (!m_content)
			return eWidget::event(event, data, data2);
		ASSERT(m_content);

		getStyle(style);

		if (!m_content)
			return 0;

		gPainter &painter = *(gPainter *)data2;
		const gDC *dc = painter.getDC();
		const auto pending = m_selection_paint.take();
		if (pending.cancel)
		{
			if (dc && dc->supportsListboxAnimations())
				painter.sendListboxAnimationCancel(m_selection_animation_token);
			m_selection_animation_sent = false;
		}
		if (pending.move)
		{
			const ePoint absolutePosition = getAbsolutePosition();
			gSelectionMove move = m_selection_move;
			move.from.moveBy(absolutePosition);
			move.to.moveBy(absolutePosition);
			move.bounds = eRect(absolutePosition, size());
			std::vector<gWindowCover> windows;
			move.covered = coveredRegion(windows);
			if (!windows.empty())
				move.windows = std::make_shared<const std::vector<gWindowCover>>(windows);
			move.source = m_selection_animation_token;
			gRGB selectionColor = style->getColor(eWindowStyleSkinned::colListboxBackgroundSelected);
			if (m_style.is_set.background_color_selected)
				selectionColor = m_style.m_background_color_selected;
			gAnimationSelectionSpec selection;
			static_cast<gSelectionMove&>(selection) = move;
			selection.backgroundColor = selectionColor;
			if (m_style.m_gradient_set[1])
			{
				selection.gradientColors = m_style.m_gradient_colors[1];
				selection.gradientOrientation = m_style.m_gradient_direction[1];
				selection.gradientAlphaBlend = m_style.m_gradient_alphablend[1];
			}
			// A gradient without the selection color below blends over the listbox itself.
			const bool fills = m_content->fillsBelowSelection();
			selection.filled = !isTransparent() && (fills || selection.gradientAlphaBlend);
			if (fills)
				selection.baseColor = selectionColor;
			else if (m_style.is_set.spacing_color)
				selection.baseColor = m_style.m_spacing_color;
			else if (m_style.is_set.background_color)
				selection.baseColor = m_style.m_background_color;
			else
				selection.baseColor = style->getColor(eWindowStyleSkinned::colListboxBackground);
			selection.radius = m_style.cornerRadius(1);
			selection.radiusEdges = m_style.cornerRadiusEdges(1);
			selection.selectionPixmap = m_style.m_selection;
			painter.sendListboxAnimation(std::move(selection));
			m_selection_animation_sent = dc && dc->supportsListboxAnimations();
		}

		const bool useScrollPixmap = !(dc && dc->isHardwareAccelerated());

		if (m_paint_pixmap && m_textPixmap && !useScrollPixmap) {
			m_paint_pixmap = false;
			m_textPixmap = nullptr;
		}

		if (m_paint_pixmap && m_textPixmap && useScrollPixmap) {
			int srcX = m_scroll_rect.x();
			int srcY = m_scroll_rect.y();

			int scrollX = 0;
			int scrollY = 0;

			// determine source offset based on scroll direction
			if (m_scroll_config.direction == eScrollConfig::scrollLeft || m_scroll_config.direction == eScrollConfig::scrollRight)
				scrollX = m_content->getScrollPos();
			else if (m_scroll_config.direction == eScrollConfig::scrollTop || m_scroll_config.direction == eScrollConfig::scrollBottom)
				scrollY = m_content->getScrollPos();

			// perform blit of the text pixmap
			eSize s(m_scroll_rect.width(), m_scroll_rect.height());
			eRect rec = m_scroll_rect;
			painter.blit(m_textPixmap, eRect(ePoint(srcX-scrollX, srcY-scrollY), s), rec, 0);

			m_paint_pixmap = false;
			// skip the normal renderText logic for scrolling
			return 0;
		}

		gRegion entryRect;
		m_content->cursorSave();
		/* byCenter: slots in front of the first entry stay empty (cursorMove would clamp to 0 and repeat entry 0) */
		const bool centerMode = m_scrollbar_scroll == byCenter && m_orientation != orGrid && !(m_lock_first_row && m_orientation == orVertical);
		int emptySlots = 0;
		if (centerMode)
			emptySlots = std::max(0, -((m_orientation == orVertical) ? m_top : m_left));
		if (m_orientation == orVertical)
			m_content->cursorMove(m_top + emptySlots - m_selected);
		else if (m_orientation == orHorizontal)
			m_content->cursorMove(m_left + emptySlots - m_selected);
		else
			m_content->cursorMove((m_max_columns * m_top) - m_selected);

		const gRegion &paint_region = *(gRegion *)data;

		if (!isTransparent())
		{
			int cornerRadius = getCornerRadius();
			int cornerRadiusEdges = getCornerRadiusEdges();
			painter.clip(paint_region);
			style->setStyle(painter, eWindowStyle::styleListboxNormal);
			if (m_style.is_set.spacing_color)
			{
				painter.setBackgroundColor(m_style.m_spacing_color);
			}
			else
			{
				if (m_style.is_set.background_color)
					painter.setBackgroundColor(m_style.m_background_color);
			}
			if (cornerRadius && cornerRadiusEdges)
			{
				painter.setRadius(cornerRadius, cornerRadiusEdges);
				painter.drawRectangle(eRect(ePoint(0, 0), size()));
			}
			else
				painter.clear();
			painter.clippop();
		}

		int line = 0;
		int m_max_items = m_orientation == orGrid ? m_max_columns * m_max_rows : m_orientation == orHorizontal ? m_max_columns
																											   : m_max_rows;
		bool lockRow = m_lock_first_row && m_orientation == orVertical && m_content->size() > 0;

		for (int posx = 0, posy = 0, i = 0; (m_orientation == orVertical) ? i <= m_max_items : i < m_max_items; posx += m_itemwidth + m_spacing.x(), ++i)
		{
			if (m_orientation == orGrid && i > 0)
			{
				if (i % m_max_columns == 0)
				{
					posy += m_itemheight + m_spacing.y();
					posx = 0;
				}
			}
			if (m_orientation == orVertical)
			{
				posx = 0;
				if (i > 0)
					posy += m_itemheight + m_spacing.y();
			}

			if (lockRow && i == 0)
			{
				/* row 0 is pinned to this slot regardless of scroll position; the walking
				   cursor (already positioned at m_top for slot i==1) must stay untouched. */
				bool selFixed = (m_selected == 0 && m_selection_enabled);
				if (selFixed)
					line = 0;

				entryRect = eRect(posx + xOffset, posy + yOffset, m_style.m_selection_width, m_style.m_selection_height);
				gRegion entry_clip_rect = paint_region & entryRect;
				if (!entry_clip_rect.empty())
				{
					int walkPos = m_content->cursorGet();
					m_content->cursorSet(0);
					m_content->paint(painter, *style, ePoint(posx + xOffset, posy + yOffset), selFixed);
					m_content->cursorSet(walkPos);
				}
				continue;
			}

			if (i < emptySlots)
				continue;

			/* byCenter: slots behind the last entry stay empty */
			if (centerMode && !m_content->cursorValid())
				break;

			bool sel = (m_selected == m_content->cursorGet() && m_content->size() && m_selection_enabled);

			if (sel)
				line = m_orientation == orGrid ? (i / m_max_columns) : i;

			entryRect = eRect(posx + xOffset, posy + yOffset, m_style.m_selection_width, m_style.m_selection_height);
			gRegion entry_clip_rect = paint_region & entryRect;

			if (!entry_clip_rect.empty())
			{
				if (m_orientation != orVertical && m_content->cursorValid())
				{
					int t = m_orientation == orGrid ? (m_top * m_max_columns) : m_left;
					if (i != (m_selected - t) || !m_selection_enabled)
						m_content->paint(painter, *style, ePoint(posx + xOffset, posy + yOffset), 0);
				}
				else if (m_orientation == orVertical)
					m_content->paint(painter, *style, ePoint(posx + xOffset, posy + yOffset), sel);
			}

			m_content->cursorMove(+1);
		}

		m_content->cursorSaveLine(line);
		m_content->cursorRestore();

		// draw selected item last for horizontal/grid orientations
		if (m_selected == m_content->cursorGet() && m_content->size() && m_selection_enabled && m_orientation != orVertical)
		{
			if (m_orientation != orGrid || m_max_items > 0)
				m_content->paint(painter, *style, getItemPostion(m_selected), 1);
		}

		// clear/repaint empty/unused space between scrollbar and listbox entries
		if (m_scrollbar && !isTransparent())
		{
			if (m_scrollbar_mode == showLeftOnDemand || m_scrollbar_mode == showLeftAlways)
			{
				style->setStyle(painter, eWindowStyle::styleListboxNormal);
				if (m_scrollbar->isVisible())
				{
					painter.clip(eRect(m_scrollbar->position() + ePoint(m_scrollbar->size().width(), 0), eSize(m_scrollbar_offset, m_scrollbar->size().height())));
				}
				else
				{
					painter.clip(eRect(m_scrollbar->position(), eSize(m_scrollbar->size().width() + m_scrollbar_offset, m_scrollbar->size().height())));
				}

				if (m_style.is_set.spacing_color)
					painter.setBackgroundColor(m_style.m_spacing_color);
				else
				{
					if (m_style.is_set.background_color)
						painter.setBackgroundColor(m_style.m_background_color);
				}
				painter.clear();
				painter.clippop();
			}
			else if (m_scrollbar_mode == showTopOnDemand || m_scrollbar_mode == showTopAlways)
			{
				style->setStyle(painter, eWindowStyle::styleListboxNormal);
				if (m_scrollbar->isVisible())
				{
					painter.clip(eRect(m_scrollbar->position() + ePoint(0, m_scrollbar->size().height()), eSize(m_scrollbar->size().width(), m_scrollbar_offset)));
				}
				else
				{
					painter.clip(eRect(m_scrollbar->position(), eSize(m_scrollbar->size().width(), m_scrollbar->size().height() + m_scrollbar_offset)));
				}
				if (m_style.is_set.spacing_color)
					painter.setBackgroundColor(m_style.m_spacing_color);
				else
				{
					if (m_style.is_set.background_color)
						painter.setBackgroundColor(m_style.m_background_color);
				}
				painter.clear();
				painter.clippop();
			}
			else if (m_scrollbar->isVisible())
			{
				style->setStyle(painter, eWindowStyle::styleListboxNormal);
				if (m_orientation == orHorizontal)
				{
					painter.clip(eRect(m_scrollbar->position() - ePoint(0, m_scrollbar_offset), eSize(m_scrollbar->size().width(), m_scrollbar_offset)));
				}
				else
				{
					painter.clip(eRect(m_scrollbar->position() - ePoint(m_scrollbar_offset, 0), eSize(m_scrollbar_offset, m_scrollbar->size().height())));
				}
				if (m_style.is_set.spacing_color)
					painter.setBackgroundColor(m_style.m_spacing_color);
				else
				{
					if (m_style.is_set.background_color)
						painter.setBackgroundColor(m_style.m_background_color);
				}
				painter.clear();
				painter.clippop();
			}
		}

		return 0;
	}

	case evtChangedSize:
		recalcSize();
		return eWidget::event(event, data, data2);

	case evtParentVisibilityChanged:
		if (!isVisible())
			cancelSelectionAnimation();
		return eWidget::event(event, data, data2);

	case evtAction:
		if (isVisible() && !isLowered())
		{
			moveSelection((long)data2, true);
			return 1;
		}
		return 0;
	default:
		return eWidget::event(event, data, data2);
	}
}

void eListbox::recalcSize()
{
	const auto before = selectionGeometry();
	m_content_changed = true;
	m_prev_scrollbar_page = -1;
	// Count with the configured spacing, justify may have stretched it for the old size.
	m_spacing = m_defined_spacing;

	bool scrollbarVisible = false;
	int xscrollBar = 0;
	[[maybe_unused]]int yscrollBar = 0;
	if (m_content)
	{
		scrollbarVisible = m_scrollbar && m_scrollbar->isVisible();
		if (scrollbarVisible)
		{
			xscrollBar = (m_orientation == orGrid) ? (m_scrollbar->size().width() + m_scrollbar_offset) : 0;
			yscrollBar = (m_orientation == orHorizontal) ? (m_scrollbar->size().height() + m_scrollbar_offset) : 0;
		}
	}
	// On the left its space stays reserved while it is hidden.
	if (m_orientation == orGrid && scrollbarOnLeft())
		xscrollBar = m_scrollbar_width + m_scrollbar_offset;

	if (m_orientation == orVertical)
	{
		m_style.m_selection_height = m_itemheight;
		m_itemwidth_set = false; // reset m_itemwidth
		if (size().width() > -1)
		{
			m_itemwidth = size().width();
			m_style.m_selection_width = m_itemwidth;
		}
		if (m_content)
			m_content->setSize(eSize(m_itemwidth, m_itemheight));
		m_max_rows = (size().height() - m_spacing.y() * 2) / (m_itemheight + m_spacing.y() * 2);
	}
	else if (m_orientation == orHorizontal)
	{
		if (size().height() > -1 && !m_itemheight_set)
		{
			m_style.m_selection_zoom = 1.0;
			m_itemheight = size().height();
			m_style.m_selection_height = m_itemheight;
		}
		if (m_content)
			m_content->setSize(eSize(m_itemwidth, m_itemheight));
		int w = size().width();
		const bool reserveOuterSpacing = (m_item_alignment & (itemHorizontalAlignCenter | itemHorizontalAlignRight)) && !(m_item_alignment & itemHorizontalAlignJustify);
		m_max_columns = listboxMaxItemsForSpace(w, m_itemwidth, m_spacing.x(), reserveOuterSpacing);
		if (m_style.m_selection_zoom > 1.0)
		{
			int item_w_zoom = (m_style.m_selection_width) - m_spacing.x();
			if (m_max_columns > 1)
			{
				if (w < (item_w_zoom + (m_max_columns - 1) * (m_itemwidth + m_spacing.x())))
					m_max_columns--;
			}
		}
	}
	else
	{
		if (m_content)
			m_content->setSize(eSize(m_itemwidth, m_itemheight));

		int w = size().width() - xscrollBar;
		int h = size().height();

		const bool reserveOuterXSpacing = (m_item_alignment & (itemHorizontalAlignCenter | itemHorizontalAlignRight)) && !(m_item_alignment & itemHorizontalAlignJustify);
		const bool reserveOuterYSpacing = (m_item_alignment & (itemVerticalAlignMiddle | itemVerticalAlignBottom)) && !(m_item_alignment & itemVerticalAlignJustify);
		m_max_columns = listboxMaxItemsForSpace(w, m_itemwidth, m_spacing.x(), reserveOuterXSpacing);
		// Rather clip a single column than show none because of the scrollbar.
		if (m_max_columns <= 0 && m_itemwidth > 0 && size().width() >= m_itemwidth)
			m_max_columns = 1;
		m_max_rows = listboxMaxItemsForSpace(h, m_itemheight, m_spacing.y(), reserveOuterYSpacing);

		if (m_style.m_selection_zoom > 1.0)
		{

			int item_w_zoom = m_style.m_selection_width - m_spacing.x();
			int item_h_zoom = m_style.m_selection_height - m_spacing.y();

			if (m_max_columns > 1)
			{
				if (w < (item_w_zoom + (m_max_columns - 1) * (m_itemwidth + m_spacing.x())))
					m_max_columns--;
			}

			if (m_max_rows > 1)
			{
				if (h < (item_h_zoom + (m_max_rows - 1) * (m_itemheight + m_spacing.y())))
					m_max_rows--;
			}
		}
	}

	/* TODO: whyever - our size could be invalid, or itemheigh could be wrongly specified. */
	if (m_max_columns < 0)
		m_max_columns = 0;
	if (m_max_rows < 0)
		m_max_rows = 0;

	if (m_content)
		recalcSizeAlignment(scrollbarVisible);


	moveSelection(justCheck);
	noteSelectionGeometryChange(before);
}

void eListbox::recalcSizeAlignment(bool scrollbarVisible)
{
	if (m_orientation != orHorizontal && scrollbarOnLeft())
		xOffset = m_scrollbar_width + m_scrollbar_offset;

	if (m_orientation != orVertical && m_item_alignment != itemAlignLeftTop)
	{

		int xscrollBar = (m_orientation == orGrid) ? ((scrollbarVisible || scrollbarOnLeft()) ? m_scrollbar_width + m_scrollbar_offset : 0) : 0;
		int yscrollBar = (m_orientation == orHorizontal) ? ((scrollbarVisible) ? m_scrollbar->size().height() + m_scrollbar_offset : 0) : 0;
		int xfullSpace = size().width() - xscrollBar;
		int yfullSpace = size().height() - yscrollBar;
		int alignment_columns = m_max_columns;
		if (m_orientation == orHorizontal && m_content && m_max_columns > 0)
		{
			int visible_items = m_content->size() - m_left;
			if (visible_items > 0 && visible_items < alignment_columns)
				alignment_columns = visible_items;
		}
		m_x_itemSpace = m_style.m_selection_width + m_defined_spacing.x();
		if (alignment_columns > 1)
		{
			m_x_itemSpace += ((alignment_columns - 1) * (m_itemwidth + m_defined_spacing.x()));

			if (m_style.m_selection_width == m_itemwidth) // no zoom : remove 1 space
				m_x_itemSpace -= m_defined_spacing.x();
			else
			{ // zoom : remove 0.5 delta of zoom
				m_x_itemSpace -= ((m_style.m_selection_width - m_itemwidth) / 2);
			}
		}

		m_y_itemSpace = m_style.m_selection_height + m_defined_spacing.y();
		if (m_max_rows > 1)
		{
			m_y_itemSpace += ((m_max_rows - 1) * (m_itemheight + m_defined_spacing.y()));
			if (m_style.m_selection_height == m_itemheight) // no zoom : remove 1 space
				m_y_itemSpace -= m_defined_spacing.y();
			else
			{ // zoom : remove 0.5 delta of zoom
				m_y_itemSpace -= ((m_style.m_selection_height - m_itemheight) / 2);
			}
		}

		int scrollbarLeftSpace = scrollbarOnLeft() ? xscrollBar : 0;
		int scrollbarTopSpace = (m_scrollbar_mode == showTopOnDemand || m_scrollbar_mode == showTopAlways) ? yscrollBar : 0;

		m_spacing = m_defined_spacing;

		if (xfullSpace > m_x_itemSpace)
		{
			xOffset = scrollbarLeftSpace;
			if (m_item_alignment & itemHorizontalAlignCenter)
				xOffset = ((xfullSpace - m_x_itemSpace) / 2) + scrollbarLeftSpace;
			if (m_item_alignment & itemHorizontalAlignRight)
				xOffset = (xfullSpace - m_x_itemSpace) + scrollbarLeftSpace;
			if ((m_item_alignment & itemHorizontalAlignJustify) && alignment_columns > 1)
			{
				m_x_itemSpace = m_style.m_selection_width + ((alignment_columns - 1) * m_itemwidth);
				int xspace = (xfullSpace - m_x_itemSpace) / (alignment_columns - 1);
				m_spacing.setX(xspace);
			}
		}
		if (yfullSpace > m_y_itemSpace)
		{
			yOffset = scrollbarTopSpace;
			if (m_item_alignment & itemVerticalAlignMiddle)
				yOffset = ((yfullSpace - m_y_itemSpace) / 2) + scrollbarTopSpace;
			if (m_item_alignment & itemVerticalAlignBottom)
				yOffset = (yfullSpace - m_y_itemSpace) + scrollbarTopSpace;
			if ((m_item_alignment & itemVerticalAlignJustify) && m_max_rows > 1)
			{
				m_y_itemSpace = m_style.m_selection_height + ((m_max_rows - 1) * m_itemheight);
				int yspace = (yfullSpace - m_y_itemSpace) / (m_max_rows - 1);
				m_spacing.setY(yspace);
			}
		}
	}

	if (m_scrollbar)
	{
		if(m_orientation != orVertical)
		{
			if (m_scrollbar_mode == showTopOnDemand || m_scrollbar_mode == showTopAlways)
			{
				yOffset = m_scrollbar_height + m_scrollbar_offset;
			}
		}
	}
}

void eListbox::setItemHeight(int h)
{
	if (h && m_itemheight != h)
	{
		m_itemheight = h;
		m_itemheight_set = true;
		m_style.m_selection_height = h;
		recalcSize();
	}
}

void eListbox::setItemWidth(int w)
{
	if (w && m_itemwidth != w)
	{
		m_itemwidth = w;
		m_itemwidth_set = true;
		m_style.m_selection_width = w;
		recalcSize();
	}
}

void eListbox::setSelectionEnable(int en)
{
	if (m_selection_enabled == en)
		return;
	m_selection_enabled = en;
	entryChanged(m_selected); /* redraw current entry */
}

void eListbox::entryAdded(int index)
{
	m_first_selectable_item = -1;
	m_last_selectable_item = -1;
	if (m_content)
	{
		if (m_orientation == orVertical)
		{
			if ((m_content->size() % m_max_rows) == 1)
				m_content_changed = true;
		}
		else if (m_orientation == orHorizontal)
		{
			if ((m_content->size() % m_max_columns) == 1)
				m_content_changed = true;
		}
		else
			m_content_changed = true;
	}

	/* manage our local pointers. when the entry was added before the current position, we have to advance. */
	/* we need to check <= - when the new entry has the (old) index of the cursor, the cursor was just moved down. */

	if (index <= m_selected)
		++m_selected;
	if (m_orientation == orVertical)
	{
		if (index <= m_top)
			++m_top;
	}
	else
	{
		if (index <= m_left)
			++m_left;
	}

	/* we have to check wether our current cursor is gone out of the screen. */
	/* moveSelection will check for this case */
	moveSelection(justCheck);

	/* now, check if the new index is visible. */
	if (m_orientation == orVertical)
	{
		if ((m_top <= index) && (index < (m_top + m_max_rows)))
		{
			/* todo, calc exact invalidation... */
			invalidate();
		}
	}
	else if (m_orientation == orHorizontal)
	{
		if ((m_left <= index) && (index < (m_left + m_max_columns)))
		{
			/* todo, calc exact invalidation... */
			invalidate();
		}
	}
	else
		invalidate();
}

void eListbox::entryRemoved(int index)
{
	m_first_selectable_item = -1;
	m_last_selectable_item = -1;

	if (m_content)
	{
		if (m_orientation == orVertical)
		{
			if (!(m_content->size() % m_max_rows))
				m_content_changed = true;
		}
		else if (m_orientation == orHorizontal)
		{
			if (!(m_content->size() % m_max_columns))
				m_content_changed = true;
		}
		else
			m_content_changed = true;
	}

	if (index == m_selected && m_content)
		m_selected = m_content->cursorGet();

	if (m_content && m_content->cursorGet() >= m_content->size())
		moveSelection(moveUp);
	else
		moveSelection(justCheck);

	if (m_orientation == orVertical)
	{
		if ((m_top <= index) && (index < (m_top + m_max_rows)))
		{
			/* todo, calc exact invalidation... */
			invalidate();
		}
	}
	else if (m_orientation == orHorizontal)
	{
		if ((m_left <= index) && (index < (m_left + m_max_columns)))
		{
			/* todo, calc exact invalidation... */
			invalidate();
		}
	}
	else
		invalidate();
}

void eListbox::entryChanged(int index)
{
	if (m_orientation == orGrid && (m_max_rows <= 0 || m_max_columns <= 0))
		return;
	gRegion inv = eRect(getItemPostion(index), eSize(m_itemwidth, m_itemheight));
	invalidate(inv);
}

void eListbox::entryReset(bool selectionHome)
{
	m_first_selectable_item = -1;
	m_last_selectable_item = -1;
	m_content_changed = true;
	m_prev_scrollbar_page = -1;
	// Cancel now: the next paint may not send it, and a key before it would replace it.
	cancelSelectionAnimation();
	int oldSel;

	if (selectionHome)
	{
		if (m_content)
			m_content->cursorHome();
		m_top = 0;
		m_left = 0;
		m_selected = 0;
	}

	if (m_content && (m_selected >= m_content->size()))
	{
		if (m_content->size())
			m_selected = m_content->size() - 1;
		else
			m_selected = 0;
		m_content->cursorSet(m_selected);
	}

	oldSel = m_selected;
	moveSelection(justCheck);
	/* if oldSel != m_selected, selectionChanged was already
	   emitted in moveSelection. we want it in any case, so otherwise,
	   emit it now. */
	if (oldSel == m_selected)
		/* emit */ selectionChanged();
	invalidate();
}

void eListbox::setSpacingColor(const gRGB &col)
{
	eWidget::setBackgroundColor(col);
	m_style.m_spacing_color = col;
	m_style.is_set.spacing_color = true;
}

void eListbox::setBackgroundColor(const gRGB &col)
{
	m_style.m_background_color = col;
	m_style.is_set.background_color = true;
}

void eListbox::setBackgroundColorSelected(const gRGB &col)
{
	m_style.m_background_color_selected = col;
	m_style.is_set.background_color_selected = true;
}

void eListbox::setBackgroundColorRows(const gRGB &col)
{
	m_style.m_background_color_rows = col;
	m_style.is_set.background_color_rows = true;
}

void eListbox::setForegroundColor(const gRGB &col)
{
	m_style.m_foreground_color = col;
	m_style.is_set.foreground_color = true;
}

void eListbox::setForegroundColorSelected(const gRGB &col)
{
	m_style.m_foreground_color_selected = col;
	m_style.is_set.foreground_color_selected = true;
}

void eListbox::setBorderWidth(int width)
{
	m_style.m_border_size = width;
	if (m_scrollbar)
		m_scrollbar->setBorderWidth(width);
}

void eListbox::setScrollbarBorderWidth(int width)
{
	m_style.m_scrollbarborder_width = width;
	m_style.is_set.scrollbarborder_width = true;
	if (m_scrollbar)
		m_scrollbar->setBorderWidth(width);
}

void eListbox::setScrollbarForegroundPixmap(ePtr<gPixmap> &pm)
{
	m_scrollbarpixmap = pm;
	if (m_scrollbar && m_scrollbarpixmap)
		m_scrollbar->setPixmap(pm);
}

void eListbox::setScrollbarBackgroundColor(gRGB &col)
{
	m_style.m_scrollbarbackground_color = col;
	m_style.is_set.scrollbarbackground_color = true;
	if (m_scrollbar)
		m_scrollbar->setBackgroundColor(col);
}

void eListbox::setScrollbarForegroundColor(gRGB &col)
{
	m_style.m_scrollbarforeground_color = col;
	m_style.is_set.scrollbarforeground_color = true;
	if (m_scrollbar)
		m_scrollbar->setForegroundColor(col);
}

void eListbox::setScrollbarBorderColor(const gRGB &col)
{
	m_style.m_scollbarborder_color = col;
	m_style.is_set.scollbarborder_color = true;
	if (m_scrollbar)
		m_scrollbar->setBorderColor(col);
}

void eListbox::setScrollbarBackgroundPixmap(ePtr<gPixmap> &pm)
{
	m_scrollbarbackgroundpixmap = pm;
	if (m_scrollbar && m_scrollbarbackgroundpixmap)
		m_scrollbar->setBackgroundPixmap(pm);
}

void eListbox::setScrollbarForegroundGradient(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend)
{
	m_style.m_scrollbarforegroundgradient_colors = {startcolor, midcolor, endcolor};
	m_style.is_set.scrollbarforegroundgradient = true;
	if (m_scrollbar)
		m_scrollbar->setForegroundGradient(m_style.m_scrollbarforegroundgradient_colors, (m_orientation == orHorizontal) ? 2 : 1, false, true);
}

void eListbox::setScrollbarBackgroundGradient(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend)
{
	m_style.m_scrollbarbackgroundgradient_colors = {startcolor, midcolor, endcolor};
	m_style.is_set.scrollbarbackgroundgradient = true;
	if (m_scrollbar)
		m_scrollbar->setBackgroundGradient(m_style.m_scrollbarbackgroundgradient_colors, (m_orientation == orHorizontal) ? 2 : 1, false);
}

void eListbox::setScrollbarRadius(int radius, uint8_t edges)
{
	m_style.m_scrollbar_radius = radius;
	m_style.m_scrollbar_edges = edges;
	if (m_scrollbar)
		m_scrollbar->setCornerRadius(radius, edges);
}

void eListbox::setItemAlignment(int align)
{
	if (m_item_alignment != align)
	{
		m_item_alignment = align;
		if (m_content)
			recalcSize();
		invalidate();
	}
}

void eListbox::invalidate(const gRegion &region)
{
	gRegion tmp(region);
	if (m_content)
		m_content->updateClip(tmp);
	eWidget::invalidate(tmp);
}

struct eListboxStyle *eListbox::getLocalStyle(void)
{
	/* transparency is set directly in the widget */
	m_style.is_set.transparent_background = isTransparent();
	return &m_style;
}

void eListbox::setOrientation(uint8_t newOrentation)
{
	if (m_orientation != newOrentation)
	{
		if (m_scrollbar)
		{
			if (newOrentation == orHorizontal)
			{
				m_scrollbar->setOrientation(eSlider::orHorizontal);
			}
			else
			{
				m_scrollbar->setOrientation(eSlider::orVertical);
			}
		}
		m_orientation = newOrentation;
		recalcSize();
	}
	invalidate();
}

void eListbox::setItemSpacing(const ePoint &spacing, bool innerOnly)
{
	if ((spacing.x() >= 0 && spacing.y() >= 0))
	{
		m_spacing = spacing;
		m_defined_spacing = spacing;
		m_spacing_innerOnly = innerOnly;
		recalcSize();
		invalidate();
	}
}

void eListbox::setFont(gFont *font)
{
	m_style.m_font = font;
	if (m_style.m_selection_zoom > 1.0)
		m_style.m_font_zoomed = new gFont(m_style.m_font->family, m_style.m_font->pointSize * m_style.m_selection_zoom);
}

void eListbox::setSelectionZoom(float zoom, int zoomContentMode)
{
	if (zoom > 1.0)
	{
		m_style.m_selection_zoom = zoom;
		if (m_style.m_font)
			m_style.m_font_zoomed = new gFont(m_style.m_font->family, m_style.m_font->pointSize * zoom);

		m_style.m_selection_width = m_itemwidth * zoom;
		m_style.m_selection_height = m_itemheight * zoom;

		m_style.is_set.zoom_content = zoomContentMode == zoomContentZoom;
		m_style.is_set.zoom_move_content = zoomContentMode == zoomContentMove;

		recalcSize();
		invalidate();
	}
}

void eListbox::setSelectionZoomSize(int width, int height, int zoomContentMode)
{

	if (m_orientation != orVertical && m_itemwidth && m_itemheight && width > m_itemwidth && height > m_itemheight)
	{

		m_style.m_selection_width = width;
		m_style.m_selection_height = height;

		m_style.m_selection_zoom = (float)width / (float)m_itemwidth;
		m_style.is_set.zoom_content = zoomContentMode == zoomContentZoom;
		m_style.is_set.zoom_move_content = zoomContentMode == zoomContentMove;

		if (m_style.m_selection_zoom > 1.0 && m_style.m_font)
			m_style.m_font_zoomed = new gFont(m_style.m_font->family, m_style.m_font->pointSize * m_style.m_selection_zoom);

		recalcSize();
		invalidate();
	}
}

ePoint eListbox::getItemPostion(int index)
{
	int posx = 0, posy = 0;
	/* same step as the paint loop, the first entry may sit behind empty center slots */
	ePoint indexSpacing = m_spacing;
	if (m_orientation == orGrid || m_orientation == orHorizontal)
	{
		posx = (m_orientation == orGrid) ? (m_itemwidth + indexSpacing.x()) * ((index - (m_top * m_max_columns)) % m_max_columns) : (m_itemwidth + indexSpacing.x()) * (index - m_left);
		posy = (m_orientation == orGrid) ? (m_itemheight + indexSpacing.y()) * ((index - (m_top * m_max_columns)) / m_max_columns) : 0;
	}
	else if (m_lock_first_row && index == 0)
		posy = 0;
	else if (m_lock_first_row)
		/* slot 0 is reserved for the pinned row, so every scrolling entry sits one slot lower */
		posy = (m_itemheight + indexSpacing.y()) * (index - m_top + 1);
	else
		posy = (m_itemheight + indexSpacing.y()) * (index - m_top);

	return ePoint(posx + xOffset, posy + yOffset);
}

#ifdef DREAMNEXTGEN
void eListbox::hapticFeedback()
{
	if (!eConfigManager::getConfigBoolValue("config.inputDevices.settings.listboxFeedback", false))
		return;

	eInputDeviceManager *manager = eInputDeviceManager::getInstance();
	if (manager && manager->available())
		manager->vibrate();
}
#endif

void eListbox::moveSelection(int dir, bool key)
{
	const unsigned long long press_us = key ? gAnimationNowUs() : 0;
	const unsigned long long previous_press_us = m_last_press_us;
	if (key)
		m_last_press_us = press_us;
	/* refuse to do anything without a valid list. */
	if (!m_content)
		return;
	/* if our list does not have one entry, don't do anything. */
	int maxItems = (m_orientation == orVertical) ? effectiveMaxRows() : m_max_columns;
	if (m_orientation == orGrid)
	{
		if (m_max_rows <= 0 || m_max_columns <= 0)
			return;
		maxItems = m_max_rows * m_max_columns;
	}

	if (!maxItems || !m_content->size())
		return;

	if (dir == refresh)
	{
		dropSelectionMove();
		invalidate();
		return;
	}
	// patch pageUp / pageDown for virtual listbox if native keys enabled
	if (m_orientation == orVertical && m_native_keys_bound)
	{
		if (dir == moveLeft)
			dir = movePageUp;
		if (dir == moveRight)
			dir = movePageDown;
	}

	bool isGrid = m_orientation == orGrid;

	/* we need the old top/sel to see what we have to redraw */
	int oldTop = m_top;
	int oldLeft = m_left;
	int oldSel = m_selected;
	const eRect oldSelectionRect = m_selection_paint.move
		? m_selection_move.from
		: itemSelectionRect(oldSel);
	int prevSel = oldSel;
	int newSel;
	int pageOffset = (m_page_size > 0 && m_scrollbar_scroll == byLine) ? m_page_size : maxItems;
	int oldRow = isGrid ? oldSel / m_max_columns : 0;
	int oldColumn = isGrid ? oldSel % m_max_columns : 0;

	bool indexChanged = dir > 100;
	if (indexChanged)
		dir -= 100;
	const bool animateSelection = !indexChanged && (dir == moveUp || dir == moveDown || dir == moveLeft || dir == moveRight);
	if (!animateSelection)
		dropSelectionMove();

	switch (dir)
	{
	case moveFirst:
		if (isGrid)
		{
			int newRow = oldRow;
			do
			{
				m_content->cursorMove(-1);
				newSel = m_content->cursorGet();
				newRow = newSel / m_max_columns;
				if (newRow != oldRow || !m_content->currentCursorSelectable())
				{
					m_content->cursorSet(prevSel);
					break;
				}
				if (newSel == prevSel)
				{
					break;
				}
				prevSel = newSel;

			} while (true);
		}
		break;
	case moveLast:
		if (isGrid)
		{
			int newRow = oldRow;
			do
			{
				m_content->cursorMove(1);
				newSel = m_content->cursorGet();
				newRow = newSel / m_max_columns;
				if (newRow != oldRow || !m_content->currentCursorSelectable())
				{
					m_content->cursorSet(prevSel);
					break;
				}
				if (newSel == prevSel)
				{
					break;
				}
				prevSel = newSel;
			} while (true);
		}
		break;
	case moveBottom:
		m_content->cursorEnd();
		[[fallthrough]];
	case moveUp:
		if (isGrid && dir != moveBottom)
		{
			int newColumn = -1;
			if(m_max_rows > 1)
			{

				int wrap = 0;
				int current = oldSel;
				do
				{
					m_content->cursorMove(-m_max_columns);
					newSel = m_content->cursorGet();
					if (current < m_max_columns)
					{
						if (m_enabled_wrap_around)
						{
							m_content->cursorEnd();
							do
							{
								m_content->cursorMove(-1);
								newSel = m_content->cursorGet();
								newColumn = newSel % m_max_columns;
							} while (oldColumn != newColumn);
						}
						else
						{
							m_content->cursorHome();
							m_content->cursorMove(oldSel);
							break;
						}
						if (wrap)
						{
							m_content->cursorHome();
							m_content->cursorMove(oldSel);
							break;
						}
						wrap ++;
					}
					current = newSel;
				} while (newSel != oldSel && !m_content->currentCursorSelectable());

			}
			break;
		}
		[[fallthrough]];
	case moveLeft:
		/* upcoming new grid feature for wrap in a line
		if (isGrid && oldColumn == 0)
		{
			m_content->cursorMove(m_max_columns);
		}
		*/
		do
		{
			m_content->cursorMove(-1);
			newSel = m_content->cursorGet();
			if (newSel == prevSel)
			{ // cursorMove reached top and left cursor position the same. Must wrap around ?
				if (m_enabled_wrap_around)
				{
					m_content->cursorEnd();
					m_content->cursorMove(-1);
					newSel = m_content->cursorGet();
				}
				else
				{
					m_content->cursorSet(oldSel);
					break;
				}
			}
			prevSel = newSel;
		} while (newSel != oldSel && !m_content->currentCursorSelectable());
		break;
	case moveTop:
		m_content->cursorHome();
		[[fallthrough]];
	case justCheck:
		if (m_content->cursorValid() && m_content->currentCursorSelectable())
			break;
		[[fallthrough]];
	case moveDown:
		if (isGrid)
		{
			if(dir == moveTop)
			{
				do
				{
					m_content->cursorMove(1);
					newSel = m_content->cursorGet();
				} while (newSel != oldSel && !m_content->currentCursorSelectable());
				break;
			}

			int current = oldSel;
			do
			{
				bool wrap = (current + m_max_columns) >= m_content->size();
				if (wrap && m_enabled_wrap_around)
				{
					m_content->cursorHome();
					m_content->cursorMove(oldColumn);
					if (m_content->currentCursorSelectable())
						break;
				}
				else
					m_content->cursorMove(indexChanged ? 1 : m_max_columns);

				if (!m_content->cursorValid())
				{ // cursorMove reached end and left cursor position past the list. Must wrap around ?
					if (m_enabled_wrap_around)
						m_content->cursorHome();
					else
						m_content->cursorSet(oldSel);
				}
				newSel = m_content->cursorGet();
				current = newSel;
			} while (newSel != oldSel && !m_content->currentCursorSelectable());
			break;
		}
		[[fallthrough]];
	case moveRight:
		/* upcoming new grid feature for wrap in a line
		if (isGrid && oldColumn >= m_max_columns)
		{
			m_content->cursorMove(-m_max_columns);
			newSel = m_content->cursorGet();
			eDebug("[eListbox] moveRight newSel=%d oldColumn=%d m_max_columns=%d" , newSel, oldColumn, m_max_columns);
		}
		*/
		do
		{
			m_content->cursorMove(1);
			if (!m_content->cursorValid())
			{ // cursorMove reached end and left cursor position past the list. Must wrap around ?
				if (m_enabled_wrap_around)
					m_content->cursorHome();
				else
					m_content->cursorSet(oldSel);
			}
			newSel = m_content->cursorGet();
		} while (newSel != oldSel && !m_content->currentCursorSelectable());
		break;
	case movePageUp:
	{
		int pageind;
		do
		{
			m_content->cursorMove(-pageOffset);
			newSel = m_content->cursorGet();
			pageind = newSel % maxItems; // rememer were we land in thsi page (could be different on topmost page)
			prevSel = newSel - pageind;	 // get top of page index
			// find first selectable entry in new page. First check bottom part, than upper part
			while (newSel != prevSel + maxItems && m_content->cursorValid() && !m_content->currentCursorSelectable())
			{
				m_content->cursorMove(1);
				newSel = m_content->cursorGet();
			}
			if (!m_content->currentCursorSelectable()) // no selectable found in bottom part of page
			{
				m_content->cursorSet(prevSel + pageind);
				while (newSel != prevSel && !m_content->currentCursorSelectable())
				{
					m_content->cursorMove(-1);
					newSel = m_content->cursorGet();
				}
			}
			if (m_content->currentCursorSelectable())
				break;
			if (newSel == 0) // at top and nothing found . Go down till something selectable or old location
			{
				while (newSel != oldSel && !m_content->currentCursorSelectable())
				{
					m_content->cursorMove(1);
					newSel = m_content->cursorGet();
				}
				break;
			}
			m_content->cursorSet(prevSel + pageind);
		} while (newSel == prevSel);
		break;
	}
	case movePageDown:
	{
		int pageind;
		do
		{
			m_content->cursorMove(pageOffset);
			if (!m_content->cursorValid())
				m_content->cursorMove(-1);
			newSel = m_content->cursorGet();
			pageind = newSel % maxItems;
			prevSel = newSel - pageind; // get top of page index
			// find a selectable entry in the new page. first look up then down from current screenlocation on the page
			while (newSel != prevSel && !m_content->currentCursorSelectable())
			{
				m_content->cursorMove(-1);
				newSel = m_content->cursorGet();
			}
			if (!m_content->currentCursorSelectable()) // no selectable found in top part of page
			{
				m_content->cursorSet(prevSel + pageind);
				do
				{
					m_content->cursorMove(1);
					newSel = m_content->cursorGet();
				} while (newSel != prevSel + maxItems && m_content->cursorValid() && !m_content->currentCursorSelectable());
			}
			if (!m_content->cursorValid())
			{
				// we reached the end of the list
				// Back up till something selectable or we reach oldSel again
				// E.g this should bring us back to the last selectable item on the original page
				do
				{
					m_content->cursorMove(-1);
					newSel = m_content->cursorGet();
				} while (newSel != oldSel && !m_content->currentCursorSelectable());
				break;
			}
			if (newSel != prevSel + maxItems)
				break;
			m_content->cursorSet(prevSel + pageind); // prepare for next page down
		} while (newSel == prevSel + maxItems);
		break;
	}
	}

	/* now, look wether the current selection is out of screen */
	m_selected = m_content->cursorGet();
	if (m_orientation == orHorizontal)
		m_left = m_selected - (m_selected % maxItems);
	else if (isGrid)
		m_top = (m_scrollbar_scroll == byLine) ? m_selected / maxItems : (m_selected / maxItems) * m_max_rows;
	else if (m_lock_first_row)
	{
		/* row 0 is pinned and excluded from paging, so page boundaries must be computed
		   on the scrollable items (index 1..) rather than on the raw content index. */
		int relSel = std::max(0, m_selected - 1);
		m_top = 1 + ((m_scrollbar_scroll == byLine) ? relSel / maxItems : (relSel / maxItems) * maxItems);
	}
	else
		m_top = (m_scrollbar_scroll == byLine) ? m_selected / maxItems : (m_selected / maxItems) * maxItems;

	/*  new scollmode by line if not on the first page .. only for vertical */
	if (m_scrollbar_scroll == byLine && m_content->size() > maxItems)
	{
		if (m_orientation == orHorizontal)
			m_left = moveSelectionLineMode((dir == moveLeft), (dir == moveRight), dir, oldSel, oldLeft, oldRow, maxItems, indexChanged, pageOffset, m_left);
		else
		{
			if(m_orientation == orGrid && indexChanged)
			{
				int newline = (m_selected / m_max_columns);
				m_top = std::max(newline - ((m_max_rows + 1) / 2) + 1, 0);
			}
			else
				m_top = moveSelectionLineMode((dir == moveUp), (dir == moveDown), dir, oldSel, oldTop, oldRow, maxItems, indexChanged, pageOffset, m_top);
		}

	}

	/* row 0 is pinned to its own fixed slot; the scrolling area must never start at it too, or it would be painted twice */
	if (m_lock_first_row && m_orientation == orVertical && !isGrid && m_top < 1)
		m_top = 1;

	/* byCenter: the selection stays on the middle slot, the entries scroll past it */
	if (m_scrollbar_scroll == byCenter && !isGrid && !(m_lock_first_row && m_orientation == orVertical))
	{
		if (m_orientation == orHorizontal)
			m_left = m_selected - maxItems / 2;
		else
			m_top = m_selected - maxItems / 2;
	}

	// if it is, then the old selection clip is irrelevant, clear it or we'll get artifacts
	if (m_orientation == orHorizontal)
	{
		if (m_left != oldLeft && m_content)
			m_content->resetClip();
	}
	else
	{
		if (m_top != oldTop && m_content)
			m_content->resetClip();
	}

	if (oldSel != m_selected)
	{
		const eRect newSelectionRect = itemSelectionRect(m_selected);
		const eRect listRect(ePoint(0, 0), size());
		const bool oldVisible = oldSelectionRect == (oldSelectionRect & listRect);
		const bool newVisible = newSelectionRect == (newSelectionRect & listRect);
		const bool viewportStable = oldTop == m_top && oldLeft == m_left;
		// A wrap moves the index against the key direction; skipping entries does not.
		const bool gridLineWrapped = isGrid && oldSel != m_selected &&
			(m_selected / m_max_columns != oldSel / m_max_columns) &&
			(dir == moveRight || dir == moveLeft);
		const bool indexWrapped = ((dir == moveDown || dir == moveRight) && m_selected < oldSel) ||
			((dir == moveUp || dir == moveLeft) && m_selected > oldSel) || gridLineWrapped;
		if (animateSelection && viewportStable && m_selection_paint.mayAnimate() && !oldSelectionRect.empty() && !newSelectionRect.empty() && oldVisible && newVisible &&
			(oldSelectionRect.x() != newSelectionRect.x() || oldSelectionRect.y() != newSelectionRect.y()))
		{
			if (!m_selection_paint.move)
			{
				m_selection_move = gSelectionMove();
				m_selection_move.from = oldSelectionRect;
				m_selection_move.previous_press_us = previous_press_us;
			}
			if (press_us)
			{
				m_selection_move.press_us = press_us;
				++m_selection_move.key_presses;
			}
			m_selection_move.to = newSelectionRect;
			m_selection_move.wrapped |= indexWrapped;
			m_selection_paint.move = true;
		}
		else
		{
			dropSelectionMove();
			if (oldSelectionRect != newSelectionRect || !viewportStable)
				m_selection_paint.invalidateGeometry();
		}
	}

	if (oldSel != m_selected) /* emit */
	{
#ifdef DREAMNEXTGEN
		if (dir != justCheck)
			hapticFeedback();
#endif
 		selectionChanged();
	}

	updateScrollBar();

	if (m_orientation == orHorizontal)
	{
		if (m_left != oldLeft)
		{
			invalidate();
		}
		else if (m_selected != oldSel)
		{
			/* redraw the old and newly selected */
			gRegion inv = itemSelectionRect(m_selected);
			inv |= itemSelectionRect(oldSel);
			invalidate(inv);
		}
	}
	else
	{
		if (m_top != oldTop)
		{
			invalidate();
		}
		else if (m_selected != oldSel)
		{
			gRegion inv = itemSelectionRect(m_selected);
			inv |= itemSelectionRect(oldSel);
			invalidate(inv);
		}
	}
}

int eListbox::moveSelectionLineMode(bool doUp, bool doDown, int dir, int oldSel, int oldTopLeft, int oldRow, int maxItems, bool indexChanged, int pageOffset, int topLeft)
{
	int oldLine = m_content->cursorRestoreLine();
	int max = m_content->size() - maxItems;
	bool customPageSize = pageOffset != maxItems;
	if (m_orientation == orGrid)
	{
		int newline = (m_selected / m_max_columns);
		if (oldRow == newline)
			return oldTopLeft;
		
		int min = oldTopLeft * m_max_columns;
		int max = std::min(min + (m_max_rows * m_max_columns),m_content->size());

		if (m_selected >= min && m_selected < max)
			return oldTopLeft;

		int maxLines = ((m_content->size() + m_max_columns - 1) / m_max_columns) - m_max_rows;

		return std::min(std::max(oldTopLeft + (newline - oldRow),0), maxLines);
	}

	bool jumpBottom = (dir == moveBottom);

	if (dir == movePageDown && m_selected > max && !customPageSize)
	{
		jumpBottom = true;
	}

	if (doUp || (customPageSize && dir == movePageUp))
	{
		if (m_selected > oldSel)
		{
			jumpBottom = true;
		}
		else if (oldLine > 0)
			oldLine -= oldSel - m_selected;

		if (oldLine < 0 && m_selected > maxItems)
			oldLine = 0;
	}

	if (m_last_selectable_item == -1 && dir == justCheck)
	{
		m_content->cursorEnd();
		do
		{
			m_content->cursorMove(-1);
			m_last_selectable_item = m_content->cursorGet();
		} while (!m_content->currentCursorSelectable());
		m_content->cursorSet(m_selected);
	}

	if (doDown || dir == movePageDown)
	{

		int newline = oldLine + (m_selected - oldSel);
		if (newline < maxItems && newline > 0)
		{
			topLeft = oldSel - oldLine;
		}
		else
		{
			topLeft = m_selected - (maxItems - 1);
			if (m_selected < maxItems)
			{
				topLeft = 0;
			}
		}

		if (m_last_selectable_item != m_content->size() - 1 && m_selected >= m_last_selectable_item)
			jumpBottom = true;
	}

	if (jumpBottom)
	{
		topLeft = max;
	}
	else if (dir == justCheck)
	{
		if (m_first_selectable_item == -1)
		{
			m_first_selectable_item = 0;
			if (m_selected > 0)
			{
				m_content->cursorHome();
				if (!m_content->currentCursorSelectable())
				{
					do
					{
						m_content->cursorMove(1);
						m_first_selectable_item = m_content->cursorGet();
					} while (!m_content->currentCursorSelectable());
				}
				m_content->cursorSet(m_selected);
				if (oldLine == 0)
					oldLine = m_selected;
			}
		}
		if (indexChanged && m_selected < maxItems)
		{
			oldLine = m_selected;
		}

		// special case for initial draw
		topLeft = m_selected - oldLine;
		if (topLeft == 0 && m_selected > maxItems)
		{
			topLeft = m_selected - (maxItems / 2);
		}
	}
	else if (doUp || dir == movePageUp)
	{
		if (m_first_selectable_item > 0 && m_selected == m_first_selectable_item)
		{
			oldLine = m_selected;
		}
		topLeft = m_selected - oldLine;
	}

	if (topLeft < 0 || oldLine < 0)
	{
		topLeft = 0;
	}

	return topLeft;
}
void eListbox::setItemCornerRadiusInternal(uint8_t index, int radius, uint8_t edges)
{
	m_style.m_itemCornerRadius[index] = radius;
	m_style.m_itemCornerRadiusEdges[index] = edges;
}

void eListbox::setItemCornerRadius(int radius, uint8_t edges)
{
	for (uint8_t x = 0; x < 4; x++)
	{
		setItemCornerRadiusInternal(x, radius, edges);
	}
}

void eListbox::setItemCornerRadiusSelected(int radius, uint8_t edges)
{
	setItemCornerRadiusInternal(1, radius, edges);
}

void eListbox::setItemCornerRadiusMarked(int radius, uint8_t edges)
{
	setItemCornerRadiusInternal(2, radius, edges);
}

void eListbox::setItemCornerRadiusMarkedandSelected(int radius, uint8_t edges)
{
	setItemCornerRadiusInternal(3, radius, edges);
}

void eListbox::setItemGradientInternal(uint8_t index, const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend)
{
	m_style.m_gradient_colors[index] = {startcolor, midcolor, endcolor};
	m_style.m_gradient_direction[index] = direction;
	m_style.m_gradient_alphablend[index] = alphablend;
	m_style.m_gradient_set[index] = true;
	invalidate();
}

void eListbox::setItemGradient(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend)
{
	setItemGradientInternal(0, startcolor, midcolor, endcolor, direction, alphablend);
}

void eListbox::setItemGradientSelected(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend)
{
	setItemGradientInternal(1, startcolor, midcolor, endcolor, direction, alphablend);
}

void eListbox::setItemGradientMarked(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend)
{
	setItemGradientInternal(2, startcolor, midcolor, endcolor, direction, alphablend);
}

void eListbox::setItemGradientMarkedandSelected(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend)
{
	setItemGradientInternal(3, startcolor, midcolor, endcolor, direction, alphablend);
}

void eListbox::setScrollText(int direction, long delay, long startDelay, long endDelay, int repeat, int stepSize, int mode) {
	if (m_scroll_config.direction == direction || direction == 0)
		return;

	m_scroll_config.direction = direction;
	m_scroll_config.repeat = repeat;
	m_scroll_config.startDelay = std::min(startDelay, 10000L);
	m_scroll_config.endDelay = std::min(endDelay, 10000L);
	m_scroll_config.delay = std::max(delay, (long)50);
	m_scroll_config.stepSize = std::max(stepSize, 1);
	m_scroll_config.mode = mode;
	m_scroll_config.cached = (mode == eScrollConfig::scrollModeBounceCached || mode == eScrollConfig::scrollModeCached || mode == eScrollConfig::scrollModeRoll);
}
