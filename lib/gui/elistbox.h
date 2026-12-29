#ifndef __lib_listbox_h
#define __lib_listbox_h

#include <lib/gui/ewidget.h>
#include <lib/gui/elabel.h>
#include <lib/gdi/ganimation.h>
#include <connection.h>
#include <vector>

class eListbox;
class eSlider;

class iListboxContent : public iObject
{
public:
	virtual ~iListboxContent() = 0;

	/* indices go from 0 to size().
	   the end is reached when the cursor is on size(),
	   i.e. one after the last entry (this mimics
	   stl behavior)

	   cursors never invalidate - they can become invalid
	   when stuff is removed. Cursors will always try
	   to stay on the same data, however when the current
	   item is removed, this won't work. you'll be notified
	   anyway. */
#ifndef SWIG
protected:
	iListboxContent();
	friend class eListbox;
	virtual void updateClip(gRegion &){};
	virtual void resetClip(){};
	virtual void cursorHome() = 0;
	virtual void cursorEnd() = 0;
	virtual int cursorMove(int count = 1) = 0;
	virtual int cursorValid() = 0;
	virtual int cursorSet(int n) = 0;
	virtual int cursorGet() = 0;

	virtual void cursorSave() = 0;
	virtual void cursorRestore() = 0;
	virtual void cursorSaveLine(int n) = 0;
	virtual int cursorRestoreLine() = 0;

	virtual int size() = 0;

	virtual int currentCursorSelectable();

	void setListbox(eListbox *lb);

	// void setOutputDevice ? (for allocating colors, ...) .. requires some work, though
	virtual void setSize(const eSize &size) = 0;

	/* the following functions always refer to the selected item */
	virtual void paint(gPainter &painter, eWindowStyle &style, const ePoint &offset, int selected) = 0;

	virtual int getItemHeight() = 0;
	virtual int getItemWidth() { return -1; }
	virtual uint8_t getOrientation() { return 1; }
	virtual int getMaxItemTextWidth() { return 1; }
	virtual int getScrollPos() { return 0; }
	/* selected rows get the selection color below their gradient and rounded shape, otherwise the listbox shows there */
	virtual bool fillsBelowSelection() { return true; }

	eListbox *m_listbox;
#endif
};

#ifndef SWIG
struct eListboxStyleSetted
{
	bool transparent_background : 1;
	bool border : 1;
	bool background_color : 1;
	bool foreground_color : 1;
	bool background_color_selected : 1;
	bool foreground_color_selected : 1;
	bool scrollbarforeground_color : 1;
	bool scrollbarbackground_color : 1;
	bool scollbarborder_color : 1;
	bool scrollbarborder_width : 1;
	bool spacing_color : 1;
	bool overlay : 1;
	bool max_rows : 1;
	bool max_columns : 1;
	bool use_vti_workaround : 1;
	bool zoom_content : 1;
	bool zoom_move_content : 1;
	bool scrollbarforegroundgradient : 1;
	bool scrollbarbackgroundgradient : 1;
	bool background_color_rows : 1;
	bool separator_color : 1;
	bool header_color : 1;
	bool wrap : 1;
	bool shrink : 1;
};

struct eListboxStyle
{
	ePtr<gPixmap> m_background, m_selection, m_overlay;
	gRGB m_background_color, m_background_color_selected, m_background_color_rows, m_foreground_color, m_foreground_color_selected, m_border_color, m_scollbarborder_color, m_scrollbarforeground_color, m_scrollbarbackground_color, m_spacing_color, m_separator_color, m_header_color;
	int m_max_columns;
	int m_max_rows;
	float m_selection_zoom;
	int m_selection_width;
	int m_selection_height;
	int m_scrollbar_radius;
	uint8_t m_scrollbar_edges;

	eListboxStyleSetted is_set;

	/*
		{transparent_background background_color background}
		{0 0 0} use global background color
		{0 1 x} use background color
		{0 0 p} use background picture
		{1 x 0} use transparent background
		{1 x p} use transparent background picture
	*/

	enum
	{
		alignLeft,
		alignTop = alignLeft,
		alignCenter,
		alignRight,
		alignBottom = alignRight,
		alignBlock
	};
	int m_valign, m_halign, m_border_size, m_scrollbarborder_width;
	int m_wrap = 0;
	ePtr<gFont> m_font, m_font_zoomed, m_valuefont, m_headerfont;
	int m_fontScaleType = 0;
	int m_fontScaleSize = 0;
	eRect m_text_padding;
	eRect m_separator_size;

	int m_itemCornerRadius[4];
	uint8_t m_itemCornerRadiusEdges[4];
	int cornerRadius(uint8_t mode) const
	{
		return m_itemCornerRadius[mode];
	}
	int cornerRadiusEdges(uint8_t mode) const
	{
		return m_itemCornerRadiusEdges[mode];
	}

	bool m_gradient_set[4], m_gradient_alphablend[4];
	uint8_t m_gradient_direction[4];
	std::vector<gRGB> m_gradient_colors[4];
	std::vector<gRGB> m_scrollbarforegroundgradient_colors;
	std::vector<gRGB> m_scrollbarbackgroundgradient_colors;
};

// After a viewport or content change the presented frame shows stale rows:
// no move animates until the next paint, the bar snaps.
struct eListboxSelectionPaint
{
	bool cancel = false;
	bool move = false;
	bool stale = false;

	void invalidateGeometry() { cancel = true; move = false; stale = true; }
	// Cancel already sent (content reset, hide, delete).
	void cancelled() { cancel = false; move = false; stale = true; }
	bool mayAnimate() const { return !stale; }
	eListboxSelectionPaint take()
	{
		const auto pending = *this;
		*this = {};
		return pending;
	}
};

// Must still match at paint time for a queued move to stay valid.
struct eListboxSelectionGeometry
{
	eRect rect;
	int top = 0, left = 0;
	eSize size;
	bool operator==(const eListboxSelectionGeometry&) const = default;
};
#endif

class eListbox : public eWidget
{
	void updateScrollBar();
	eRect itemSelectionRect(int index);
	eRect selectionRect();

public:
	eListbox(eWidget *parent);
	~eListbox();

	PSignal0<void> selectionChanged;

	enum
	{
		showOnDemand,
		showAlways,
		showNever,
		showLeftOnDemand,
		showLeftAlways,
		showTopOnDemand,
		showTopAlways,
		showOnDemandShrink,
	};

	enum
	{
		byPage,
		byLine,
		byCenter
	};

	enum
	{
		DefaultScrollBarWidth = 10,
		DefaultScrollBarOffset = 5,
		DefaultScrollBarBorderWidth = 1,
		DefaultScrollBarScroll = eListbox::byPage,
		DefaultScrollBarMode = eListbox::showNever,
		DefaultWrapAround = true
	};
	enum
	{
		orVertical = 1,
		orHorizontal = 2,
		orGrid = 3
	};

	enum
	{
		itemVerticalAlignTop = 1 << 0,
		itemVerticalAlignMiddle = 1 << 1,
		itemVerticalAlignBottom = 1 << 2,
		itemVerticalAlignJustify = 1 << 3,
		itemHorizontalAlignLeft = 1 << 4,
		itemHorizontalAlignCenter = 1 << 5,
		itemHorizontalAlignRight = 1 << 6,
		itemHorizontalAlignJustify = 1 << 7,
	};

	enum
	{
		itemAlignLeftTop = itemVerticalAlignTop + itemHorizontalAlignLeft,
		itemAlignLeftMiddle = itemVerticalAlignMiddle + itemHorizontalAlignLeft,
		itemAlignLeftBottom = itemVerticalAlignBottom + itemHorizontalAlignLeft,
		itemAlignRightTop = itemVerticalAlignTop + itemHorizontalAlignRight,
		itemAlignRightMiddle = itemVerticalAlignMiddle + itemHorizontalAlignRight,
		itemAlignRightBottom = itemVerticalAlignBottom + itemHorizontalAlignRight,
		itemAlignCenterTop = itemVerticalAlignTop + itemHorizontalAlignCenter,
		itemAlignCenterMiddle = itemVerticalAlignMiddle + itemHorizontalAlignCenter,
		itemAlignCenterBottom = itemVerticalAlignBottom + itemHorizontalAlignCenter,
		itemAlignJustifyTop = itemVerticalAlignTop + itemHorizontalAlignJustify,
		itemAlignJustifyMiddle = itemVerticalAlignMiddle + itemHorizontalAlignJustify,
		itemAlignJustifyBottom = itemVerticalAlignBottom + itemHorizontalAlignJustify,
		itemAlignJustifyLeft = itemVerticalAlignJustify + itemHorizontalAlignLeft,
		itemAlignJustifyRight = itemVerticalAlignJustify + itemHorizontalAlignRight,
		itemAlignJustifyFull = itemVerticalAlignJustify + itemHorizontalAlignJustify
	};

	enum
	{
		zoomContentZoom, // zoom all the content based on zoom level
		zoomContentMove, // don't zoom the content and move the left/top position of the content
		zoomContentOff	 // don't zoom the content and leave the left/top position of the content
	};

	void setItemAlignment(int align);
	void setScrollbarScroll(uint8_t scroll);
	void setScrollbarMode(uint8_t mode);
	void setWrapAround(bool state) { m_enabled_wrap_around = state; }

	/* Pins entry 0 to a fixed on-screen slot (vertical orientation only);
	   it stays visible while the remaining entries scroll below it. */
	void setLockFirstRow(bool lock);
	bool getLockFirstRow() const { return m_lock_first_row; }

	void setOrientation(uint8_t orientation);
	void setContent(iListboxContent *content);

	void allowNativeKeys(bool allow);
	void enableAutoNavigation(bool allow) { allowNativeKeys(allow); }

	int getCurrentIndex() const;
	void moveSelection(int dir, bool key = false);
	void moveSelectionTo(int index);
	void moveToEnd(); // Deprecated
	bool atBegin() const;
	bool atEnd() const;

	void goTop() { moveSelection(moveTop); }
	void goBottom() { moveSelection(moveBottom); }
	void goLineUp() { moveSelection(moveUp, true); }
	void goLineDown() { moveSelection(moveDown, true); }
	void goPageUp() { moveSelection(movePageUp); }
	void goPageDown() { moveSelection(movePageDown); }
	void goLeft() { moveSelection(moveLeft, true); }
	void goRight() { moveSelection(moveRight, true); }

	// for future use
	void goPageLeft() { moveSelection(movePageLeft); }
	void goPageRight() { moveSelection(movePageRight); }
	void goFirst() { moveSelection(moveFirst); }
	void goLast() { moveSelection(moveLast); }

	enum ListboxActions
	{
		moveUp,
		moveDown,
		moveTop,
		moveBottom,
		movePageUp,
		movePageDown,
		justCheck,
		refresh,
		moveLeft,
		moveRight,
		moveFirst,				// for future use
		moveLast,				// for future use
		movePageLeft,			// for future use
		movePageRight,			// for future use
		moveEnd = moveBottom,	// deprecated
		pageUp = movePageUp,	// deprecated
		pageDown = movePageDown, // deprecated
		prevPage = movePageUp,	// OpenViX compatibility
		nextPage = movePageDown	// OpenViX compatibility
	};

	void setItemHeight(int h);
	void setItemWidth(int w);
	void setSelectionEnable(int en);

	void setBackgroundColor(const gRGB &col) override;
	void setBackgroundColorSelected(const gRGB &col);
	void setForegroundColor(const gRGB &col);
	void setForegroundColorSelected(const gRGB &col);
	void setBackgroundColorRows(const gRGB &col);

	void setSpacingColor(const gRGB &col);
	void clearSpacingColor() { m_style.is_set.spacing_color = false; }

	void clearBackgroundColor() override { m_style.is_set.background_color = false; }
	void clearBackgroundColorSelected() { m_style.is_set.background_color_selected = false; }
	void clearForegroundColor() { m_style.is_set.foreground_color = false; }
	void clearForegroundColorSelected() { m_style.is_set.foreground_color_selected = false; }

	void setBorderColor(const gRGB &col) override { m_style.m_border_color = col; }
	void setBorderWidth(int width) override;

	void setWidgetBorderColor(const gRGB &col) override { setBorderColor(col); }
	void setWidgetBorderWidth(int width) override { setBorderWidth(width); }

	void setBackgroundPixmap(ePtr<gPixmap> &pm) { m_style.m_background = pm; }
	void setSelectionPixmap(ePtr<gPixmap> &pm) { m_style.m_selection = pm; }
	void setSelectionBorderHidden() { m_style.is_set.border = true; }

	void setScrollbarForegroundPixmap(ePtr<gPixmap> &pm);
	void setScrollbarBackgroundPixmap(ePtr<gPixmap> &pm);
	void setScrollbarBorderWidth(int width);

	void setScrollbarWidth(int size) { m_scrollbar_width = size; }
	void setScrollbarHeight(int size) { m_scrollbar_height = size; }
	void setScrollbarOffset(int size) { m_scrollbar_offset = size; }
	void setScrollbarLength(int size) { m_scrollbar_length = size; }

	void setFont(gFont *font);
	void setEntryFont(gFont *font) { m_style.m_font = font; }
	void setValueFont(gFont *font) { m_style.m_valuefont = font; }
	void setHeaderFont(gFont *font) { m_style.m_headerfont = font; }
	void setFontScale(int scaleType, int size) { m_style.m_fontScaleType = scaleType; m_style.m_fontScaleSize = size; }

	void setVAlign(int align) { m_style.m_valign = align; }
	void setHAlign(int align) { m_style.m_halign = align; }
	void setWrap(int wrap) { m_style.m_wrap = wrap; m_style.is_set.wrap = true; }
	void setUseVTIWorkaround(void) { m_style.is_set.use_vti_workaround = true; }

	void setPadding(const eRect &padding) override { m_style.m_text_padding = padding; }
	eRect getPadding() override { return m_style.m_text_padding; }

	void setScrollbarBorderColor(const gRGB &col);
	void setScrollbarForegroundColor(gRGB &col);
	void setScrollbarBackgroundColor(gRGB &col);

	void setScrollbarForegroundGradient(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend);
	void setScrollbarBackgroundGradient(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend);
	void setScrollbarRadius(int radius, uint8_t edges);

	void setMaxRows(int rows)
	{
		m_style.m_max_rows = rows;
		m_style.is_set.max_rows = true;
	};
	void setMaxColumns(int columns)
	{
		m_style.m_max_columns = columns;
		m_style.is_set.max_columns = true;
	};
	void setItemSpacing(const ePoint &spacing, bool innerOnly = false);

	void setItemCornerRadius(int radius, uint8_t edges);
	void setItemCornerRadiusSelected(int radius, uint8_t edges);
	void setItemCornerRadiusMarked(int radius, uint8_t edges);
	void setItemCornerRadiusMarkedandSelected(int radius, uint8_t edges);

	void setItemGradient(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend);
	void setItemGradientSelected(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend);
	void setItemGradientMarked(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend);
	void setItemGradientMarkedandSelected(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend);

	void setSelectionZoom(float zoom, int zoomContentMode = 0);
	void setSelectionZoomSize(int width, int height, int zoomContentMode = 0);

	void setSeparatorColor(const gRGB &col) { 
		m_style.m_separator_color = col;
		m_style.is_set.separator_color = true;
	}

	void setSeparatorSize(const eRect &size) { 
		m_style.m_separator_size = size;
	}

	void setHeaderColor(const gRGB &col) { 
		m_style.m_header_color = col;
		m_style.is_set.header_color = true;
	}

	void setOverlay(ePtr<gPixmap> &pm)
	{
		m_style.m_overlay = pm;
		m_style.is_set.overlay = true;
	}

	void setPageSize(int size) { m_page_size = size; }

	static void setDefaultScrollbarStyle(int width, int offset, int borderwidth, uint8_t scroll, uint8_t mode, bool enablewraparound)
	{
		defaultScrollBarWidth = width;
		defaultScrollBarOffset = offset;
		defaultScrollBarBorderWidth = borderwidth;
		defaultScrollBarScroll = scroll;
		defaultWrapAround = enablewraparound;
		defaultScrollBarMode = mode;
	}

	static void setDefaultPadding(const eRect &padding) { defaultPadding = padding; }

	static void setDefaultScrollbarRadius(int radius, uint8_t radiusEdges)
	{
		defaultScrollbarRadius = radius;
		defaultScrollbarRadiusEdges = radiusEdges;
	}

	static void setDefaultItemRadius(int radius, uint8_t radiusEdges)
	{
		defaultItemRadius[0] = radius;
		defaultItemRadiusEdges[0] = radiusEdges;
	}
	static void setDefaultItemRadiusSelected(int radius, uint8_t radiusEdges)
	{
		defaultItemRadius[1] = radius;
		defaultItemRadiusEdges[1] = radiusEdges;
	}
	static void setDefaultItemRadiusMarked(int radius, uint8_t radiusEdges)
	{
		defaultItemRadius[2] = radius;
		defaultItemRadiusEdges[2] = radiusEdges;
	}
	static void setDefaultItemRadiusMarkedAndSelected(int radius, uint8_t radiusEdges)
	{
		defaultItemRadius[3] = radius;
		defaultItemRadiusEdges[3] = radiusEdges;
	}

	static void setDefaultHorizontalAlignment(int alignment)
	{
		defaultHorizontalAlignment = alignment;
	}

	static void setDefaultVerticalAlignment(int alignment)
	{
		defaultVerticalAlignment = alignment;
	}

	void setTopIndex(int idx);
	void setStartIndex(int index);
	int getStartIndex() const { return (m_orientation == orHorizontal) ? m_left : m_top; }

	bool getWrapAround() const { return m_enabled_wrap_around; }
	uint8_t getScrollbarScroll() const { return m_scrollbar_scroll; }
	uint8_t getScrollbarMode() const { return m_scrollbar_mode; }
	int getScrollbarWidth() const { return m_scrollbar_width; }
	int getScrollbarHeight() const { return m_scrollbar_height; }
	int getScrollbarOffset() const { return m_scrollbar_offset; }
	int getScrollbarBorderWidth() const { return m_scrollbar_border_width; }
	int getItemAlignment() const { return m_item_alignment; }
	int getPageSize() const { return m_page_size; }
	int getItemHeight() const { return m_itemheight; }
	int getItemWidth() const { return m_itemwidth; }
	uint8_t getOrientation() const { return m_orientation; }
	int getTopIndex() const { return m_top; }
	bool getSelectionEnable() const { return m_selection_enabled; }
	gFont *getFont() const { return m_style.m_font; }
	gFont *getEntryFont() const { return m_style.m_font; }
	gFont *getValueFont() const { return m_style.m_valuefont; }
	gFont *getHeaderFont() const { return m_style.m_headerfont; }
	int getItemsPerPage() const {
		if (m_orientation == orHorizontal)
			return m_max_columns;
		else if (m_orientation == orGrid)
			return m_max_columns * m_max_rows;
		else
			return effectiveMaxRows();
		}

	int getCurrentPage() const
	{
		if (m_content)
		{
			int max = 0;
			if (m_orientation == orGrid)
				max = m_max_columns * m_max_rows;
			else
				max = (m_orientation == orHorizontal) ? m_max_columns : effectiveMaxRows();
			if (max > 0)
			{
				return (m_content->cursorGet() / max) + 1;
			}
		}
		return 0;
	}

	int getPageCount() const
	{
		if (m_content)
		{
			int max = 0;
			if (m_orientation == orGrid)
				max = m_max_columns * m_max_rows;
			else
				max = (m_orientation == orHorizontal) ? m_max_columns : effectiveMaxRows();
			if (max > 0)
			{
				return (int)std::ceil((float)m_content->size() / (float)max);
			}
		}
		return 0;
	}
	int getMaxItemTextWidth() const { return m_content->getMaxItemTextWidth(); }
	void redrawItemByIndex(int index) { entryChanged(index); }

	int getScrollbarListOffset() const;

	void setScrollText(int direction, long delay, long startDelay, long endDelay, int repeat, int stepSize, int mode);


#ifndef SWIG
	struct eListboxStyle *getLocalStyle(void);

	/* entryAdded: an entry was added *before* the given index. it's index is the given number. */
	void entryAdded(int index);
	/* entryRemoved: an entry with the given index was removed. */
	void entryRemoved(int index);
	/* entryChanged: the entry with the given index was changed and should be redrawn. */
	void entryChanged(int index);
	/* the complete list changed. you should not attemp to keep the current index. */
	void entryReset(bool cursorHome = true);

	int getEntryTop() const;
	void invalidate(const gRegion &region = gRegion::invalidRegion()) override;

	// scroll
	eScrollConfig m_scroll_config;
	bool m_paint_pixmap = false;
	eRect m_scroll_rect;
	ePtr<gPixmap> m_textPixmap;

protected:
	int event(int event, void *data = 0, void *data2 = 0);
	void recalcSize();

private:
	ePoint getItemPostion(int index);
	int moveSelectionLineMode(bool doUp, bool doDown, int dir, int oldSel, int oldTopLeft, int oldRow, int maxItems, bool indexChanged, int pageOffset, int topLeft);
	void recalcSizeAlignment(bool scrollbarVisible);
#ifdef DREAMNEXTGEN
	void hapticFeedback();
#endif
	/* row count available for scrolling; one less than m_max_rows when the first row is locked */
	int effectiveMaxRows() const { return (m_lock_first_row && m_orientation == orVertical && m_max_rows > 1) ? m_max_rows - 1 : m_max_rows; }
	int setScrollbarPosition();
	bool scrollbarOnLeft() const { return m_scrollbar && (m_scrollbar_mode == showLeftOnDemand || m_scrollbar_mode == showLeftAlways); }
	void setItemCornerRadiusInternal(uint8_t index, int radius, uint8_t edges);
	void setItemGradientInternal(uint8_t index, const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend);

	static int defaultScrollBarWidth;
	static int defaultScrollBarOffset;
	static int defaultScrollBarBorderWidth;
	static uint8_t defaultScrollBarScroll;
	static uint8_t defaultScrollBarMode;
	static bool defaultWrapAround;
	static eRect defaultPadding;
	static int defaultItemRadius[4];
	static uint8_t defaultItemRadiusEdges[4];
	static int defaultScrollbarRadius;
	static uint8_t defaultScrollbarRadiusEdges;
	static int defaultHorizontalAlignment;
	static int defaultVerticalAlignment;

	int m_prev_scrollbar_page = -1;
	uint8_t m_scrollbar_mode = showNever;
	uint8_t m_scrollbar_scroll = byPage;
	bool m_content_changed = false;
	static unsigned long long newSelectionToken();
	unsigned long long m_selection_animation_token = newSelectionToken();
	eListboxSelectionPaint m_selection_paint;
	eListboxSelectionGeometry selectionGeometry() { return {selectionRect(), m_top, m_left, size()}; }
	void noteSelectionGeometryChange(const eListboxSelectionGeometry& before);
	// List coordinates; valid while m_selection_paint.move.
	gSelectionMove m_selection_move;
	bool m_selection_animation_sent = false;
	// Hide, delete, reset: end the gesture now.
	void cancelSelectionAnimation();
	// Keeps a queued cancel.
	void dropSelectionMove() { m_selection_paint.move = false; }
	unsigned long long m_last_press_us = 0;
	bool m_enabled_wrap_around = false;
	bool m_itemwidth_set = false;
	bool m_itemheight_set = false;

	int m_scrollbar_width = 10;
	int m_scrollbar_height = 10;
	int m_scrollbar_length = 0;
	int m_scrollbar_offset;
	int m_scrollbar_border_width;
	int m_top = 0, m_left = 0, m_selected = 0;
	int m_itemheight = 25;
	int m_itemwidth = 25;
	uint8_t m_orientation = orVertical;
	int m_max_columns = 0;
	int m_max_rows = 0;
	int m_selection_enabled = 1;
	int m_page_size = 0;
	int m_item_alignment = 0;
	int xOffset = 0;
	int yOffset = 0;
	int m_x_itemSpace = 0;
	int m_y_itemSpace = 0;

	bool m_native_keys_bound = false;
	int m_first_selectable_item = -1;
	int m_last_selectable_item = -1;
	int m_scrollbar_calcsize;
	bool m_lock_first_row = false;

	ePoint m_spacing;
	ePoint m_defined_spacing;
	bool m_spacing_innerOnly;
	ePtr<iListboxContent> m_content;
	eSlider *m_scrollbar = nullptr;
	eListboxStyle m_style;
	ePtr<gPixmap> m_scrollbarpixmap, m_scrollbarbackgroundpixmap;
#endif
};

#endif
