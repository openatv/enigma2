#ifndef __lib_gui_elistboxcontent_h
#define __lib_gui_elistboxcontent_h

#include <lib/python/python.h>
#include <lib/gui/elistbox.h>
#include <memory>
#include <unordered_map>
#include <vector>

class eListboxPythonStringContent : public virtual iListboxContent
{
	DECLARE_REF(eListboxPythonStringContent);

public:
	eListboxPythonStringContent();
	~eListboxPythonStringContent();

	void updateEntry(int index, SWIG_PYOBJECT(ePyObject) entry);
	void setList(SWIG_PYOBJECT(ePyObject) list);
	void setOrientation(uint8_t orientation);
	void setItemHeight(int height);
	void setItemWidth(int width);
	PyObject *getCurrentSelection();
	int getCurrentSelectionIndex() { return m_cursor; }
	void invalidateEntry(int index);
	void invalidate();
	eSize getItemSize() { return m_itemsize; }
	int getMaxItemTextWidth() override;
	uint8_t getOrientation() { return m_orientation; }
	
#ifndef SWIG
protected:
	void cursorHome();
	void cursorEnd();
	int cursorMove(int count = 1);
	int cursorValid();
	int cursorSet(int n);
	int cursorGet();
	virtual int currentCursorSelectable();

	void cursorSave();
	void cursorRestore();
	void cursorSaveLine(int n);
	int cursorRestoreLine();
	int size();

	RESULT connectItemChanged(const sigc::slot<void()> &itemChanged, ePtr<eConnection> &connection);

	// void setOutputDevice ? (for allocating colors, ...) .. requires some work, though
	void setSize(const eSize &size);

	/* the following functions always refer to the selected item */
	virtual void paint(gPainter &painter, eWindowStyle &style, const ePoint &offset, int selected);

	int getItemHeight() { return m_itemheight; }
	int getItemWidth() { return m_itemwidth; }
	int getScrollPos() override { return m_scroll_pos; } // Returns the current scroll position in pixels.

private:
	int m_saved_cursor_line = 0;
	ePtr<gFont> m_font_zoomed;
	// scroll

protected:
	int m_cursor = 0;
	int m_saved_cursor = 0;
	ePyObject m_list;
	eSize m_itemsize;
	int m_itemheight = 25;
	int m_itemwidth = 25;
	int m_max_text_width = -1; // -1 means not yet calculated
	uint8_t m_orientation = 1;

	// scroll
	std::string m_scroll_text_str;
	int m_scroll_index = -1;
	ePtr<eTimer> scrollTimer;
	eSize m_text_size;
	eSize m_scroll_size;

	int m_scroll_pos = 0;
	bool m_scroll_text = false;
	bool m_scroll_started = false;
	int m_repeat_count = 0;
	bool m_scroll_swap = false;
	bool m_end_delay_active = false;
	eTextPara *m_scrollPara = nullptr;
	eRect m_scrollParaArea;
	ePoint m_scrollParaOffset;
	int m_scrollParaFlags = 0;
	std::string m_scrollParaText;
	void updateScrollPosition();
	void stopScroll();
	void updateTextSize(std::string& text, gFont* font, int flags, gRGB& border_color, int border_size, bool useScrollPixmap);
	void createScrollPixmap(std::string& text, gFont* font, int flags, gRGB& border_color, int border_size);
	bool canUseScrollPara(const gDC *dc, int flags, int border_size) const;
	bool ensureScrollPara(const eRect &area, const std::string &text, gFont *font, int flags, ePoint &offset);
	void clearScrollPara();

#endif
};

class eListboxPythonConfigContent : public eListboxPythonStringContent
{
public:
	void paint(gPainter &painter, eWindowStyle &style, const ePoint &offset, int selected) override;
	void setSeperation(int sep) { m_seperation = sep; }
	int getEntryLeftOffset();
	int getHeaderLeftOffset();
	int getIndentSize();
	int currentCursorSelectable() override;
	void setSlider(int height, int space)
	{
		m_slider_height = height;
		m_slider_space = space;
	}
	eSize calculateEntryTextSize(const std::string &string, bool headerFont = true);

private:
	int m_seperation = 0;   // pixel separation between label and value
	int m_slider_height = 10; // height of the filled slider bar in pixels
	int m_slider_space = 2;   // spacing between slider bar and its frame in pixels
	std::map<int, std::shared_ptr<int>> m_text_offset; // Shared with the render thread.
};

class eListboxPythonMultiContent : public eListboxPythonStringContent
{
	ePyObject m_buildFunc;
	ePyObject m_selectableFunc;
	ePyObject m_template;
	ePyObject m_templatesList;
	std::vector<ePyObject> m_templates;
	eRect m_selection_clip;
	gRegion m_clip, m_old_clip;

public:
	eListboxPythonMultiContent();
	~eListboxPythonMultiContent();
	enum
	{
		TYPE_RECT,
		TYPE_TEXT,
		TYPE_PROGRESS,
		TYPE_LINEAR_GRADIENT,
		TYPE_LINEAR_GRADIENT_ALPHABLEND,
		TYPE_PIXMAP,
		TYPE_PIXMAP_ALPHATEST,
		TYPE_PIXMAP_ALPHABLEND,
		TYPE_PROGRESS_PIXMAP
	};
	void paint(gPainter &painter, eWindowStyle &style, const ePoint &offset, int selected) override;
	int currentCursorSelectable() override;
	void setList(SWIG_PYOBJECT(ePyObject) list);
	void setFont(int fnt, gFont *font);
	void setBuildFunc(SWIG_PYOBJECT(ePyObject) func);
	void setSelectableFunc(SWIG_PYOBJECT(ePyObject) func);
	void setSelectionClip(eRect &rect, bool update = false);
	void updateClip(gRegion &);
	void resetClip();
	void entryRemoved(int idx);
	void setTemplate(SWIG_PYOBJECT(ePyObject) tmplate);
	void setTemplates(SWIG_PYOBJECT(ePyObject) templates);
#ifndef SWIG
	bool fillsBelowSelection() override { return false; }
#endif
	int getMaxItemTextWidth() override;
protected:
	virtual void setBuildArgs(int selected) {} // intended extension point for subclasses // NOSONAR
	virtual bool getIsMarked(int selected) { return false; } // intended extension point for subclasses
	bool m_servicelist = false;
	ePyObject m_pArgs;

private:
	std::unordered_map<int, ePtr<gFont>> m_fonts;
	std::unordered_map<int, ePtr<gFont>> m_fonts_zoomed;
	ePyObject selectTemplate(ePyObject items);
};

#ifdef SWIG
#define RT_HALIGN_BIDI 0
#define RT_HALIGN_LEFT 1
#define RT_HALIGN_RIGHT 2
#define RT_HALIGN_CENTER 4
#define RT_HALIGN_BLOCK 8
#define RT_VALIGN_TOP 0
#define RT_VALIGN_CENTER 16
#define RT_VALIGN_BOTTOM 32
#define RT_WRAP 64
#define RT_ELLIPSIS 128
#define RT_BLEND 256
#define RT_UNDERLINE 512
#define RT_SCROLL 1024
#define BT_ALPHATEST 1
#define BT_ALPHABLEND 2
#define BT_SCALE 4
#define BT_KEEP_ASPECT_RATIO 8
#define BT_FIXRATIO 8
#define BT_HALIGN_LEFT 0
#define BT_HALIGN_CENTER 16
#define BT_HALIGN_RIGHT 32
#define BT_VALIGN_TOP 0
#define BT_VALIGN_CENTER 64
#define BT_VALIGN_BOTTOM 128
#define BT_ALIGN_CENTER BT_HALIGN_CENTER | BT_VALIGN_CENTER

#define GRADIENT_OFF 0
#define GRADIENT_VERTICAL 1
#define GRADIENT_HORIZONTAL 2

#define RADIUS_TOP_LEFT 1
#define RADIUS_TOP_RIGHT 2
#define RADIUS_TOP 3
#define RADIUS_BOTTOM_LEFT 4
#define RADIUS_BOTTOM_RIGHT 8
#define RADIUS_BOTTOM 12
#define RADIUS_LEFT 5
#define RADIUS_RIGHT 10
#define RADIUS_ALL RADIUS_TOP | RADIUS_BOTTOM

#endif // SWIG

#endif
