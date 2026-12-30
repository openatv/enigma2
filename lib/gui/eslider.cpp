#include <lib/gui/eslider.h>
#include <lib/gui/ewindowstyleskinned.h>
#include <algorithm>
#include <cmath>

int eSlider::defaultSliderBorderWidth = eSlider::DefaultBorderWidth;

eSlider::eSlider(eWidget *parent)
	: eWidget(parent), m_have_slider_border_color(false), m_have_foreground_color(false), m_scrollbar(false), m_pixel_mode(false),
	  m_min(0), m_max(0), m_value(0), m_start(0), m_slider_border_width(0), m_orientation(orHorizontal), m_orientation_swapped(0)
{
	m_slider_border_width = eSlider::defaultSliderBorderWidth;
}

void eSlider::setIsScrollbar()
{
	m_scrollbar = true;
}

void eSlider::setGradientMode(bool explicitMode)
{
	if (m_explicit_gradients != explicitMode)
	{
		m_explicit_gradients = explicitMode;
		invalidate();
	}
}

void eSlider::setPixmap(ePtr<gPixmap> &pixmap)
{
	setPixmap(pixmap.operator->());
}

void eSlider::setPixmap(gPixmap *pixmap)
{
	m_pixmap = pixmap;
	event(evtChangedSlider);
}

void eSlider::setBackgroundPixmap(ePtr<gPixmap> &pixmap)
{
	setBackgroundPixmap(pixmap.operator->());
}

void eSlider::setBackgroundPixmap(gPixmap *pixmap)
{
	m_backgroundpixmap = pixmap;
	invalidate();
}

void eSlider::setPixmapScale(int flags)
{
	if (m_scale != flags)
	{
		m_scale = flags;
		invalidate();
	}
}

void eSlider::setForegroundColor(const gRGB &color)
{
	m_foreground_color = color;
	m_have_foreground_color = true;
	invalidate();
}

void eSlider::setBackgroundColor(const gRGB &color)
{
	eWidget::setBackgroundColor(color);
	invalidate();
}

void eSlider::setAlphatest(int alphatest)
{
	m_alphatest = alphatest;
	setTransparent(alphatest);
}

int eSlider::event(int event, void *data, void *data2)
{
	switch (event)
	{
	case evtPaint:
	{
		if (m_orientation == orCircular)
		{
			ePtr<eWindowStyle> style;
			getStyle(style);
			eWidget::event(evtPaint, data, data2); // Plain widget background, nothing when transparent.
			paintRing(*(gPainter *)data2, style);
			return 0;
		}

		ePtr<eWindowStyle> style;

		eSize s(size());
		getStyle(style);

		/* paint background */
		const int cornerRadius = getCornerRadius();
		if (!cornerRadius && !isGradientSet() && !(m_explicit_gradients && m_background_gradient_set))
			eWidget::event(evtPaint, data, data2);

		gPainter &painter = *(gPainter *)data2;

		bool drawborder = (m_slider_border_width > 0);
		const uint8_t legacyGradientDirection = m_orientation == orHorizontal ? GRADIENT_HORIZONTAL : GRADIENT_VERTICAL;

		if (m_backgroundpixmap)
		{
			if (cornerRadius)
				painter.setRadius(cornerRadius, getCornerRadiusEdges());
			painter.blit(m_backgroundpixmap, ePoint(0, 0), eRect(), isTransparent() ? gPainter::BT_ALPHATEST : 0);
		}
		else if (m_have_background_color && !cornerRadius && !m_background_gradient_set)
		{
			painter.setBackgroundColor(m_background_color);
			painter.clear();
		}
		else if (!cornerRadius && !m_background_gradient_set)
		{
			style->setStyle(painter, m_scrollbar ? eWindowStyle::styleScollbar : eWindowStyle::styleSlider);
		}

		if (cornerRadius || m_background_gradient_set)
		{
			painter.setRadius(cornerRadius, getCornerRadiusEdges());
			const uint8_t gradientDirection = m_explicit_gradients ? m_background_gradient_direction : legacyGradientDirection;

			if (drawborder)
			{
				if (m_have_slider_border_color)
					painter.setBackgroundColor(m_slider_border_color);
				else
				{
					const gRGB color = style->getColor(m_scrollbar ? eWindowStyleSkinned::colScrollbarBorder : eWindowStyleSkinned::colSliderBorder);
					painter.setBackgroundColor(color);
				}
				painter.drawRectangle(eRect(ePoint(0, 0), size()));
				if (m_background_gradient_set)
					painter.setGradient(m_background_gradient_colors, gradientDirection, m_background_gradient_alphablend, 0);
				else
					painter.setBackgroundColor(m_have_background_color ? m_background_color : gRGB(0, 0, 0));
				painter.setRadius(cornerRadius, getCornerRadiusEdges());
				painter.drawRectangle(eRect(m_slider_border_width, m_slider_border_width, size().width() - m_slider_border_width * 2, size().height() - m_slider_border_width * 2));
				drawborder = false;
			}
			else if (m_explicit_gradients && m_background_gradient_set)
			{
				painter.setGradient(m_background_gradient_colors, gradientDirection, m_background_gradient_alphablend, 0);
				painter.drawRectangle(eRect(ePoint(0, 0), size()));
			}
			else if (m_have_background_color)
			{
				painter.setBackgroundColor(m_background_color);
				painter.drawRectangle(eRect(ePoint(0, 0), size()));
			}
			else
			{
				style->setStyle(painter, m_scrollbar ? eWindowStyle::styleScollbar : eWindowStyle::styleSlider);
			}
		}


		if (!m_pixmap)
		{
			if (cornerRadius || m_foreground_gradient_set)
			{
				if (m_foreground_gradient_set)
				{
					// Keep legacy axis/full-size semantics unless this widget explicitly opts in.
					const uint8_t gradientDirection = m_explicit_gradients ? m_foreground_gradient_direction : legacyGradientDirection;
					const int gradientSize = m_explicit_gradients
						? (gradientDirection == GRADIENT_VERTICAL ? s.height() : s.width()) - m_slider_border_width * 2
						: (m_orientation == orHorizontal ? m_currently_filled.extends.height() : m_currently_filled.extends.width());
					painter.setGradient(m_foreground_gradient_colors, gradientDirection, m_foreground_gradient_alphablend, m_foreground_gradient_fullcolor ? 0 : gradientSize);
				}
				else
				{
					if (m_have_foreground_color)
					{
						painter.setBackgroundColor(m_foreground_color);
					}
					else
					{
						const gRGB color = style->getColor(m_scrollbar ? eWindowStyleSkinned::colScrollbarForeground : eWindowStyleSkinned::colSliderForeground);
						painter.setBackgroundColor(color);
					}
				}
				painter.setRadius(cornerRadius, getCornerRadiusEdges());
				eRect rect = eRect(m_currently_filled.extends);
				if (m_orientation == orHorizontal)
					rect.setHeight(size().height() - m_slider_border_width * 2);
				else
					rect.setWidth(size().width() - m_slider_border_width * 2);
				painter.drawRectangle(rect);
			}
			else
			{
				if (m_have_foreground_color)
					painter.setForegroundColor(m_foreground_color);
				painter.fill(m_currently_filled);
			}
		}
		else
		{
			if (cornerRadius)
				painter.setRadius(cornerRadius, getCornerRadiusEdges());

			if(m_scale && (m_pixmap->size().width() != m_currently_filled.extends.width() || m_pixmap->size().height() != m_currently_filled.extends.height()))
				painter.blitScale(m_pixmap, eRect(ePoint(0,0),s),m_currently_filled.extends, isTransparent() ? gPainter::BT_ALPHATEST : 0, m_scale);
			else
				painter.blit(m_pixmap, ePoint(0, 0), m_currently_filled.extends, isTransparent() ? gPainter::BT_ALPHATEST : 0);

		}

		// Border
		if (drawborder)
		{

			if (m_have_slider_border_color)
				painter.setForegroundColor(m_slider_border_color);
			else
			{
				style->setStyle(painter, m_scrollbar ? eWindowStyle::styleScollbarBorder : eWindowStyle::styleSliderBorder);
			}
			painter.fill(eRect(0, 0, s.width(), m_slider_border_width));
			painter.fill(eRect(0, m_slider_border_width, m_slider_border_width, s.height() - m_slider_border_width));
			painter.fill(eRect(m_slider_border_width, s.height() - m_slider_border_width, s.width() - m_slider_border_width, m_slider_border_width));
			painter.fill(eRect(s.width() - m_slider_border_width, m_slider_border_width, m_slider_border_width, s.height() - m_slider_border_width));
		}

		return 0;
	}
	case evtChangedSlider:
	{
		if (m_orientation == orCircular)
		{
			invalidate(); // paintRing() redraws the cached ring only when its inputs changed.
			return 0;
		}

		int num_pix = 0, start_pix = 0;
		const gRegion old_currently_filled = m_currently_filled;

		// calculate the pixel size of the thumb
		const int offset = m_slider_border_width * 2;
		const int pixsize = (m_orientation == orHorizontal) ? size().width() - offset : size().height() - offset;

		if (m_min < m_max)
		{
			int val_range = m_max - m_min;
			if (m_pixel_mode)
			{
				// don't round
				start_pix = m_start + m_slider_border_width;
				num_pix = m_value - m_start + m_slider_border_width;
			}
			else
			{
				// calculate the start_pix and num_pix with correct scaling and repective borderwidth
				start_pix = (m_start * pixsize / val_range) + m_slider_border_width;
				num_pix = (m_value * pixsize / val_range) + m_slider_border_width - start_pix;
			}

			if (m_orientation_swapped)
				start_pix = pixsize - num_pix - start_pix;
		}

		if (start_pix < 0)
		{
			num_pix += start_pix;
			start_pix = 0;
		}

		if (num_pix < 0)
			num_pix = 0;

		if (m_orientation == orHorizontal)
			m_currently_filled = eRect(start_pix, m_slider_border_width, num_pix, pixsize);
		else
			m_currently_filled = eRect(m_slider_border_width, start_pix, pixsize, num_pix);

		const int cornerRadius = getCornerRadius();

		if (cornerRadius || (m_explicit_gradients && m_foreground_gradient_set && m_foreground_gradient_fullcolor))
		{
			invalidate(old_currently_filled);
			invalidate(m_currently_filled);
		}
		else
		{
			// redraw what *was* filled before and now isn't.
			invalidate(m_currently_filled - old_currently_filled);
			// redraw what wasn't filled before and is now.
			invalidate(old_currently_filled - m_currently_filled);
		}

		return 0;
	}
	default:
		return eWidget::event(event, data, data2);
	}
}

void eSlider::setValue(int value)
{
	m_value = value;
	event(evtChangedSlider);
}

void eSlider::setStartEnd(int start, int end, bool pixel)
{
	m_pixel_mode = pixel;
	m_have_explicit_start = true;
	m_value = end;
	m_start = start;
	event(evtChangedSlider);
}

void eSlider::setOrientation(uint8_t orientation, uint8_t swapped)
{
	if (m_orientation == orCircular && orientation != orCircular)
	{
		m_ring_pixmap = nullptr;
		invalidate(); // The bar's dirty region does not cover the previous ring.
	}
	m_orientation = orientation;
	m_orientation_swapped = swapped;
	event(evtChangedSlider);
}

void eSlider::setRingWidth(int width)
{
	if (m_ring_width != width)
	{
		m_ring_width = width;
		invalidate();
	}
}

static inline float ringClamp(float v)
{
	return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

/*
 * orCircular: foregroundColor = arc, borderColor = track (full ring behind the arc, optional),
 * ringWidth = stroke width. The arc starts at 12 o'clock and runs from start (setStartEnd) to value.
 * Its ends are round, or flat when the ring is too thick for round caps (inner radius < half width).
 * Colours may be semi-transparent. Gradients and pixmaps are not used.
 */
void eSlider::paintRing(gPainter &painter, ePtr<eWindowStyle> &style)
{
	const eSize s = size();
	const int diameter = std::min(s.width(), s.height());
	if (diameter <= 0)
		return;

	const gRGB fg = m_have_foreground_color ? m_foreground_color : style->getColor(m_scrollbar ? eWindowStyleSkinned::colScrollbarForeground : eWindowStyleSkinned::colSliderForeground);

	RingKey key;
	key.w = s.width();
	key.h = s.height();
	key.width = m_ring_width > 0 ? m_ring_width : std::max(1, diameter / 10);
	key.min = m_min;
	key.max = m_max;
	key.start = m_have_explicit_start ? m_start : m_min;
	key.value = m_value;
	key.swapped = m_orientation_swapped;
	key.fg = fg.argb();
	key.have_track = m_have_slider_border_color;
	key.track = key.have_track ? m_slider_border_color.argb() : 0;

	if (!m_ring_pixmap || !(key == m_ring_key))
	{
		m_ring_pixmap = new gPixmap(s, 32, gPixmap::accelNever);
		gUnmanagedSurface *surface = m_ring_pixmap->surface;

		const float twoPi = 6.28318530718f;
		const double range = static_cast<double>(m_max) - m_min;
		const float f0 = range > 0 ? ringClamp((static_cast<double>(key.start) - m_min) / range) : 0.0f;
		const float f1 = range > 0 ? ringClamp((static_cast<double>(m_value) - m_min) / range) : 0.0f;
		const bool full = f1 - f0 >= 1.0f;
		const bool empty = f1 <= f0;
		const float a0 = f0 * twoPi, a1 = f1 * twoPi;

		const float dir = m_orientation_swapped ? -1.0f : 1.0f;
		const float cx = s.width() / 2.0f, cy = s.height() / 2.0f;
		const float outer = diameter / 2.0f;
		const float half = std::min(static_cast<float>(key.width), outer) / 2.0f;
		const float mid = outer - half; // Radius of the stroke centre, outer edge on the widget edge.
		const float inner = mid - half;
		const float u0x = dir * sinf(a0), u0y = -cosf(a0); // Unit vectors of the start and end rays.
		const float u1x = dir * sinf(a1), u1y = -cosf(a1);
		const float c0x = cx + mid * u0x, c0y = cy + mid * u0y; // Centres of the round caps.
		const float c1x = cx + mid * u1x, c1y = cy + mid * u1y;
		// Round caps only while they fit beside the hole, otherwise they reach across the centre into the gap.
		const bool roundCaps = inner >= half;

		// Skin colours carry transparency in 'a' (0 = opaque), the 32 bpp pixmap carries opacity.
		const gRGB track(key.track);
		const float fgOpacity = (255 - fg.a) / 255.0f;
		const float trackOpacity = key.have_track ? (255 - track.a) / 255.0f : 0.0f;

		for (int y = 0; y < s.height(); ++y)
		{
			gRGB *dst = (gRGB *)((uint8_t *)surface->data + y * surface->stride);
			const float dy = y + 0.5f - cy;
			for (int x = 0; x < s.width(); ++x, ++dst)
			{
				const float dx = x + 0.5f - cx;
				const float r = sqrtf(dx * dx + dy * dy);
				const float ring = ringClamp(std::min(outer + 0.5f - r, inner > 0.0f ? r - inner + 0.5f : 1.0f));
				if (ring <= 0.0f)
				{
					dst->value = 0;
					continue;
				}
				float arc = 0.0f;
				if (full)
					arc = ring;
				else if (!empty)
				{
					float angle = atan2f(dir * dx, -dy);
					if (angle < 0.0f)
						angle += twoPi;
					const bool inside = angle >= a0 && angle <= a1;
					if (roundCaps)
					{
						if (inside)
							arc = ring;
						else
						{
							const float d0 = hypotf(x + 0.5f - c0x, y + 0.5f - c0y);
							const float d1 = hypotf(x + 0.5f - c1x, y + 0.5f - c1y);
							arc = ringClamp(half + 0.5f - std::min(d0, d1));
						}
					}
					else // Flat ends, anti-aliased by the distance to the nearest end ray.
					{
						const float t0 = dx * u0x + dy * u0y, t1 = dx * u1x + dy * u1y;
						const float d0 = t0 > 0.0f ? fabsf(dx * u0y - dy * u0x) : r;
						const float d1 = t1 > 0.0f ? fabsf(dx * u1y - dy * u1x) : r;
						const float d = std::min(d0, d1);
						arc = ring * ringClamp(inside ? d + 0.5f : 0.5f - d);
					}
				}
				const float af = arc * fgOpacity;
				// Both layers share the same anti-aliased ring edge.
				const float at = std::max(0.0f, ring - af) * trackOpacity;
				const float alpha = af + at;
				if (alpha <= 0.0f)
				{
					dst->value = 0;
					continue;
				}
				dst->r = (unsigned char)((fg.r * af + track.r * at) / alpha + 0.5f);
				dst->g = (unsigned char)((fg.g * af + track.g * at) / alpha + 0.5f);
				dst->b = (unsigned char)((fg.b * af + track.b * at) / alpha + 0.5f);
				dst->a = (unsigned char)(alpha * 255.0f + 0.5f);
			}
		}
		m_ring_key = key;
	}

	painter.blit(m_ring_pixmap, ePoint(0, 0), eRect(), gPainter::BT_ALPHABLEND);
}

void eSlider::setRange(int min, int max)
{
	m_min = min;
	m_max = max;
	event(evtChangedSlider);
}

// Mapping Functions
void eSlider::setScrollbarForegroundPixmap(ePtr<gPixmap> &pixmap)
{
	setPixmap(pixmap.operator->());
}

void eSlider::setScrollbarForegroundPixmap(gPixmap *pixmap)
{
	setPixmap(pixmap);
}

void eSlider::setScrollbarBackgroundPixmap(ePtr<gPixmap> &pixmap)
{
	setBackgroundPixmap(pixmap.operator->());
}

void eSlider::setScrollbarBackgroundPixmap(gPixmap *pixmap)
{
	setBackgroundPixmap(pixmap);
}

void eSlider::setScrollbarBorderWidth(int width)
{
	setBorderWidth(width);
}

void eSlider::setScrollbarBorderColor(const gRGB &color)
{
	setBorderColor(color);
}

void eSlider::setScrollbarForegroundColor(const gRGB &color)
{
	setForegroundColor(color);
}

void eSlider::setScrollbarBackgroundColor(const gRGB &color)
{
	setBackgroundColor(color);
}

void eSlider::setScrollbarBackgroundGradient(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend)
{
	setBackgroundGradient(startcolor, midcolor, endcolor, direction, alphablend);
}

void eSlider::setScrollbarForegroundGradient(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend, bool fullColor)
{
	setForegroundGradient(startcolor, midcolor, endcolor, direction, alphablend, fullColor);
}

void eSlider::setForegroundGradient(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend, bool fullColor)
{
	m_foreground_gradient_colors = {startcolor, midcolor, endcolor};
	m_foreground_gradient_direction = direction;
	m_foreground_gradient_alphablend = alphablend;
	m_foreground_gradient_fullcolor = fullColor;
	m_foreground_gradient_set = true;
	invalidate();
}

void eSlider::setForegroundGradient(const std::vector<gRGB> &colors, uint8_t direction, bool alphablend, bool fullColor)
{
	m_foreground_gradient_colors = colors;
	m_foreground_gradient_direction = direction;
	m_foreground_gradient_alphablend = alphablend;
	m_foreground_gradient_fullcolor = fullColor;
	m_foreground_gradient_set = true;
	invalidate();
}

void eSlider::setBackgroundGradient(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend)
{
	m_background_gradient_colors = {startcolor, midcolor, endcolor};
	m_background_gradient_direction = direction;
	m_background_gradient_alphablend = alphablend;
	m_background_gradient_set = true;
	invalidate();
}

void eSlider::setBackgroundGradient(const std::vector<gRGB> &colors, uint8_t direction, bool alphablend)
{
	m_background_gradient_colors = colors;
	m_background_gradient_direction = direction;
	m_background_gradient_alphablend = alphablend;
	m_background_gradient_set = true;
	invalidate();
}
