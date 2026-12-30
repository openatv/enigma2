#ifndef __lib_gui_eslider_h
#define __lib_gui_eslider_h

#include <lib/gui/ewidget.h>

class eSlider : public eWidget
{
	int m_alphatest;

public:
	eSlider(eWidget *parent);
	void setValue(int val);
	void setStartEnd(int start, int end, bool pixel = false);
	void setRange(int min, int max);
	enum
	{
		orHorizontal,
		orVertical,
		orCircular = 0x20 // Ring that fills clockwise from 12 o'clock (counter-clockwise when swapped).
	};
	void setOrientation(uint8_t orientation, uint8_t swapped = 0);
	// Border functions needs to be override because we using local variables for slider and the paint of the widget should not use the local variables
	void setBorderWidth(int width) override { setWidgetBorderWidth(width); }
	void setBorderColor(const gRGB &color) override { setWidgetBorderColor(color); }
	void setWidgetBorderWidth(int width) override { 
			m_slider_border_width = width; 
			invalidate(); 
		}
	void setWidgetBorderColor(const gRGB &color) override { 
			m_slider_border_color = color;
			m_have_slider_border_color = true;
			invalidate(); 
		}
	void setForegroundColor(const gRGB &color);
	void setBackgroundColor(const gRGB &color) override;
	void setPixmap(gPixmap *pixmap);
	void setPixmap(ePtr<gPixmap> &pixmap);
	void setBackgroundPixmap(gPixmap *pixmap);
	void setBackgroundPixmap(ePtr<gPixmap> &pixmap);
	void setPixmapScale(int flags);
	void setAlphatest(int alphatest); /* 1 for alphatest, 2 for alphablend */
	void setIsScrollbar();
	void setGradientMode(bool explicitMode);
	void setRingWidth(int width); // Stroke width for orCircular, 0 = automatic (a tenth of the diameter).
	static void setDefaultBorderWidth(int borderwidth)
	{
		defaultSliderBorderWidth = borderwidth;
	}

	enum
	{
		DefaultBorderWidth = 0
	};

	int getBorderWidth() { return m_slider_border_width; }

	// Mapping functions to have the same attributes for eListBox and Scrollabel
	void setScrollbarBorderWidth(int width);
	void setScrollbarBorderColor(const gRGB &color);
	void setScrollbarForegroundPixmap(gPixmap *pixmap);
	void setScrollbarForegroundPixmap(ePtr<gPixmap> &pixmap);
	void setScrollbarBackgroundPixmap(gPixmap *pixmap);
	void setScrollbarBackgroundPixmap(ePtr<gPixmap> &pixmap);
	void setScrollbarForegroundColor(const gRGB &color);
	void setScrollbarBackgroundColor(const gRGB &color); // dummy function not implemented yet reserved for future use.

	void setForegroundGradient(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend, bool fullColor = false);
	void setForegroundGradient(const std::vector<gRGB> &colors, uint8_t direction, bool alphablend, bool fullColor = false);
	void setScrollbarForegroundGradient(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend, bool fullColor = false);

	void setBackgroundGradient(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend);
	void setBackgroundGradient(const std::vector<gRGB> &colors, uint8_t direction, bool alphablend);
	void setScrollbarBackgroundGradient(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend);

protected:
	int event(int event, void *data = 0, void *data2 = 0);

private:
	enum eSliderEvent
	{
		evtChangedSlider = evtUserWidget
	};
	bool m_have_slider_border_color, m_have_foreground_color, m_scrollbar, m_pixel_mode;
	int m_min, m_max, m_value, m_start, m_slider_border_width, m_scale = 0;
	uint8_t m_orientation, m_orientation_swapped;
	ePtr<gPixmap> m_pixmap, m_backgroundpixmap;
	ePtr<gPixmap> m_scrollbarslidepixmap, m_scrollbarslidebackgroundpixmap;

	gRegion m_currently_filled;
	gRGB m_slider_border_color, m_foreground_color;

	static int defaultSliderBorderWidth;

	bool m_background_gradient_set = false;
	bool m_explicit_gradients = false;
	bool m_background_gradient_alphablend = false;
	uint8_t m_background_gradient_direction = 0;
	std::vector<gRGB> m_background_gradient_colors;

	bool m_foreground_gradient_set = false;
	bool m_foreground_gradient_alphablend = false;
	bool m_foreground_gradient_fullcolor = false;
	uint8_t m_foreground_gradient_direction = 0;
	std::vector<gRGB> m_foreground_gradient_colors;

#ifndef SWIG
	// orCircular: the ring is drawn anti-aliased into a cached 32 bpp pixmap and blended onto the widget.
	int m_ring_width = 0;
	bool m_have_explicit_start = false;
	ePtr<gPixmap> m_ring_pixmap;
	struct RingKey
	{
		int w = -1, h = -1, width = -1, min = 0, max = 0, start = 0, value = 0;
		uint8_t swapped = 0;
		uint32_t fg = 0, track = 0;
		bool have_track = false;
		bool operator==(const RingKey &o) const
		{
			return w == o.w && h == o.h && width == o.width && min == o.min && max == o.max && start == o.start && value == o.value &&
				swapped == o.swapped && fg == o.fg && track == o.track && have_track == o.have_track;
		}
	} m_ring_key;
	void paintRing(gPainter &painter, ePtr<eWindowStyle> &style);
#endif

};

#endif
