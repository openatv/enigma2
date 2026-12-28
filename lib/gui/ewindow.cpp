#include <lib/gui/ewindow.h>
#include <lib/gui/ewidgetdesktop.h>
#include <lib/driver/avcontrol.h>

#include <lib/gui/ewindowstyle.h>
#include <lib/gui/ewindowstyleskinned.h>

#include <lib/gdi/epng.h>
#include <functional>

int eWindow::m_has_animation_mode = -1;

eWindow::eWindow(eWidgetDesktop *desktop, int z): eWidget(0)
{
	m_flags = 0;

	const bool desktop_supports_animation = desktop && desktop->supportsShowHideAnimations();
	if (eWindow::m_has_animation_mode == -1 || (desktop_supports_animation && eWindow::m_has_animation_mode == 0))
	{
		eDebug("[eWindow] animation mode %s", desktop_supports_animation ? "supported" : "not supported");
		eWindow::m_has_animation_mode = desktop_supports_animation ? 1 : 0;
	}
	m_animation_mode = desktop_supports_animation ? 0x11 : 0;
	
	m_desktop = desktop;
	completionTimer = eTimer::create(eApp);
	CONNECT(completionTimer->timeout, eWindow::checkAnimationCompletion);
		/* ask style manager for current style */
	ePtr<eWindowStyleManager> mgr;
	eWindowStyleManager::getInstance(mgr);

	ePtr<eWindowStyle> style;
	if (mgr)
		mgr->getStyle(desktop->getStyleID(), style);

		/* when there is either no style manager or no style, revert to simple style. */
	if (!style)
		style = new eWindowStyleSimple();

	setStyle(style);

	setZPosition(z); /* must be done before addRootWidget */

		/* we are the parent for the child window. */
		/* as we are in the constructor, this is thread safe. */
	m_child = this;
	m_child = new eWidget(this);
	desktop->addRootWidget(this);
}

eWindow::~eWindow()
{
	completionTimer->stop();
	animationCompletion.reset();
	if (m_desktop->getStyleID() == 0 && eAVControl::getInstance())
		eAVControl::getInstance()->setOSDWindowVisible(this, false);
	m_desktop->removeRootWidget(this);
	m_child->destruct();
}

void eWindow::setTitle(const std::string &string)
{
	if (m_title == string)
		return;
	m_title = string;
	event(evtTitleChanged);
}

std::string eWindow::getTitle() const
{
	return m_title;
}

void eWindow::setBackgroundColor(const gRGB &col)
{
		/* set background color for child, too */
	eWidget::setBackgroundColor(col);
	m_child->setBackgroundColor(col);
}

void eWindow::setFlag(int flags)
{
	const int oldFlags = m_flags;
	m_flags |= flags;
	if (flags & (wfModal | wfModalFull))
		setModal(m_flags & wfModalFull ? 2 : 1);
	borderFlagChanged(oldFlags);
}

void eWindow::clearFlag(int flags)
{
	const int oldFlags = m_flags;
	m_flags &= ~flags;
	if (flags & (wfModal | wfModalFull))
		setModal(m_flags & wfModalFull ? 2 : (m_flags & wfModal ? 1 : 0));
	borderFlagChanged(oldFlags);
}

void eWindow::borderFlagChanged(int oldFlags)
{
	/* Relayout an already sized window (skin reload) when wfNoBorder toggles. */
	const eSize clientSize = csize();
	if (!((oldFlags ^ m_flags) & wfNoBorder) || clientSize.width() <= 0 || clientSize.height() <= 0)
		return;
	resize(clientSize);
	invalidate();
}

int eWindow::event(int event, void *data, void *data2)
{
	switch (event)
	{
	case evtWillChangeSize:
	{
		eSize &new_size = *static_cast<eSize*>(data);
		eSize &offset = *static_cast<eSize*>(data2);
		if (!(m_flags & wfNoBorder))
		{
			ePtr<eWindowStyle> style;
			if (!getStyle(style))
			{
//			eDebug("[eWindow] evtWillChangeSize to %d %d", new_size.width(), new_size.height());
				style->handleNewSize(this, new_size, offset);
			}
		}
		else
		{
			/* No decoration: drop the inset left over from a bordered layout. */
			m_child->move(ePoint(0, 0));
			m_child->resize(new_size);
		}
		break;
	}
	case evtPaint:
	{
		if (!(m_flags & wfNoBorder))
		{
			ePtr<eWindowStyle> style;
			if (!getStyle(style))
			{
				gPainter &painter = *static_cast<gPainter*>(data2);
				style->paintWindowDecoration(this, painter, m_title);
			}
		}
		return 0;
	}
	case evtTitleChanged:
			/* m_visible_region contains, in contrast to m_visible_with_childs,
			   only the decoration. though repainting the whole decoration is bad,
			   repainting the whole window is even worse. */
		invalidate(m_visible_region);
		break;
	default:
		break;
	}
	return eWidget::event(event, data, data2);
}

void eWindow::show()
{
	if (m_osdAutoHideActive && m_desktop->getStyleID() == 0 && eAVControl::getInstance())
		eAVControl::getInstance()->setOSDWindowVisible(this, true);
	if (m_animationStyle > 0 || (m_animationStyle < 0 && (m_animation_mode & 0x01)))
	{
		beginAnimation(true);
	}
	eWidget::show();
}

void eWindow::hide()
{
	if (m_desktop->getStyleID() == 0 && eAVControl::getInstance())
		eAVControl::getInstance()->setOSDWindowVisible(this, false);
	if (m_animationStyle > 0 || (m_animationStyle < 0 && (m_animation_mode & 0x10)))
	{
		beginAnimation(false);
	}
	eWidget::hide();
}

bool eWindow::isFading() const
{
	return animationCompletion && !animationCompletion->done;
}

void eWindow::beginAnimation(bool show)
{
	animationCompletion = std::make_shared<gAnimationCompletion>();
	completingShow = show;
	gAnimationWindowSpec window;
	window.rect = animationRect();
	window.show = show;
	window.style = m_animationStyle;
	window.durationMs = m_animationDurationMs;
	if ((m_flags & wfNoBorder) && window.rect == eRect(position(), size()))
	{
		window.radius = getCornerRadius();
		window.radiusEdges = getCornerRadiusEdges();
	}
	m_desktop->sendWindowAnimation(window, animationCompletion);
	completionTimer->start(20, false);
}

void eWindow::checkAnimationCompletion()
{
	if (!animationCompletion || !animationCompletion->done)
		return;
	completionTimer->stop();
	animationCompletion.reset();
	if (completingShow)
		showAnimationFinished();
	else
		hideAnimationFinished();
}

void eWindow::setOSDAutoHideActive(bool active)
{
	m_osdAutoHideActive = active;
	if (m_desktop->getStyleID() == 0 && eAVControl::getInstance())
		eAVControl::getInstance()->setOSDWindowVisible(this, active && isVisible());
}

void eWindow::setAnimationMode(int mode)
{ 
	/*
	 * 0x00 = animation off
	 * 0x01 = show on
	 * 0x10 = hide on
	 * 0x11 = animation on
	 */
	m_animation_mode = (m_desktop && m_desktop->supportsShowHideAnimations()) ? mode : 0;
}

void eWindow::setAnimationStyle(int style, int durationMs)
{
	m_animationStyle = m_desktop && m_desktop->supportsShowHideAnimations() ? style : -1;
	m_animationDurationMs = durationMs;
}

eRect eWindow::animationRect() const
{
	const eRect full(position(), size());
	if ((m_animationStyle != 22 && m_animationStyle != 23) || !m_desktop || size().height() < m_desktop->size().height() * 3 / 4)
		return full;
	// Fullscreen transparent InfoBar skins also contain clocks/weather at the top.
	// Slide the lower widget group; leave the rest at its declared screen position.
	// Use widget geometry, never a skin-specific fixed pixel height.
	eRect lower;
	const int minimumY = full.top() + full.height() / 2;
	std::function<void(const eWidget*, ePoint)> collect = [&](const eWidget* parent, ePoint origin) {
		for (ePtrList<eWidget>::const_iterator i = parent->m_childs.begin(); i != parent->m_childs.end(); ++i) {
			const eWidget* widget = *i;
			if (!(widget->m_vis & eWidget::wVisShow))
				continue;
			const ePoint point = origin + widget->position();
			const eRect rect = eRect(point, widget->size()) & full;
			if (!rect.empty() && rect.top() >= minimumY)
				lower = lower.empty() ? rect : lower | rect;
			collect(widget, point);
		}
	};
	collect(this, position());
	return lower.empty() ? full : lower;
}

void eWindow::setBackgroundGradient(const gRGB &startcolor, const gRGB &midcolor, const gRGB &endcolor, uint8_t direction, bool alphablend)
{
	/* set background gradient for child, too */
	eWidget::setBackgroundGradient(startcolor, midcolor, endcolor, direction, alphablend);
	m_child->setBackgroundGradient(startcolor, midcolor, endcolor, direction, alphablend);
}

void eWindow::setCornerRadius(int radius, uint8_t edges)
{
	/* set corner radius for child, too */
	eWidget::setCornerRadius(radius, edges);
	m_child->setCornerRadius(radius, edges);
}
