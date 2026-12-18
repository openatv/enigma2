#include <unistd.h>
#include <fstream>
#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <lib/gdi/grc.h>
#include <lib/gdi/font.h>
#include <lib/base/init.h>
#include <lib/base/init_num.h>
#include <lib/base/esimpleconfig.h>

//#define GFX_DEBUG_DRAWRECT

#ifdef GFX_DEBUG_DRAWRECT
#include "../base/benchmark.h"
#endif

#ifndef SYNC_PAINT
void *gRC::thread_wrapper(void *ptr)
{
	return ((gRC *)ptr)->thread();
}
#endif

gRC *gRC::instance = 0;

static unsigned long long monotonicMs()
{
	struct timespec now = {};
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (unsigned long long)now.tv_sec * 1000ULL + now.tv_nsec / 1000000ULL;
}

gRC::gRC() : rp(0), wp(0)
#ifdef SYNC_PAINT
			 ,
			 m_notify_pump(eApp, 0, "gRC")
#else
			 ,
			 m_notify_pump(eApp, 1, "gRC")
#endif
			 ,
			 m_spinner_enabled(0), m_spinneronoff(1), m_spinner_suspended(0), m_spinner_suspend_until(0), m_prev_idle_count(0) // NOSONAR
{
	ASSERT(!instance);
	instance = this;
	CONNECT(m_notify_pump.recv_msg, gRC::recv_notify);
#ifndef SYNC_PAINT
	pthread_mutex_init(&mutex, 0);
	pthread_cond_init(&cond, 0);
	pthread_attr_t attr;
	pthread_attr_init(&attr);
	if (pthread_attr_setstacksize(&attr, 2048 * 1024) != 0)
		eDebug("[gRC] Error: pthread_attr_setstacksize failed!");
	int res = pthread_create(&the_thread, &attr, thread_wrapper, this);
	pthread_attr_destroy(&attr);
	if (res)
		eFatal("[gRC] Error: Thread couldn't be created!");
	else
		eDebug("[gRC] Thread created successfully.");
#endif
}

#ifdef CONFIG_ION
void gRC::lock()
{
#ifndef SYNC_PAINT
	pthread_mutex_lock(&mutex);
#endif
}

void gRC::unlock()
{
#ifndef SYNC_PAINT
	pthread_mutex_unlock(&mutex);
#endif
}
#endif

DEFINE_REF(gRC);

gRC::~gRC()
{
	instance = 0;
	gOpcode o;
	o.opcode = gOpcode::shutdown;
	submit(o);
#ifndef SYNC_PAINT
	eDebug("[gRC] Waiting for gRC thread shutdown.");
	pthread_join(the_thread, 0);
	eDebug("[gRC] Thread has finished.");
#endif
}

void gRC::submit(const gOpcode &o)
{
	while (1)
	{
#ifndef SYNC_PAINT
		pthread_mutex_lock(&mutex);
#endif
		int tmp = wp + 1;
		if (tmp == MAXSIZE)
			tmp = 0;
		if (tmp == rp)
		{
#ifndef SYNC_PAINT
			pthread_cond_signal(&cond); // wakeup gdi thread
			pthread_mutex_unlock(&mutex);
#else
			thread();
#endif
			// eDebug("[gRC] Render buffer full.");
			// fflush(stdout);
			usleep(1000); // wait 1 msec
			continue;
		}
		int free = rp - wp;
		if (free <= 0)
			free += MAXSIZE;
		queue[wp++] = o;
		if (wp == MAXSIZE)
			wp = 0;
		if (o.opcode == gOpcode::flush || o.opcode == gOpcode::shutdown || o.opcode == gOpcode::notify || o.opcode == gOpcode::invoke)
#ifndef SYNC_PAINT
			pthread_cond_signal(&cond); // wakeup gdi thread
		pthread_mutex_unlock(&mutex);
#else
			thread(); // paint
#endif
		break;
	}
}

void gRC::invoke(const std::function<void()>& function, gDC* dc)
{
#ifndef SYNC_PAINT
	if (pthread_equal(pthread_self(), the_thread)) {
		function();
		return;
	}
#endif
	std::mutex mutex;
	std::condition_variable completed;
	bool done = false;
	std::function<void()> call = [&]() {
		function();
		std::lock_guard<std::mutex> lock(mutex);
		done = true;
		completed.notify_one();
	};
	gOpcode op;
	op.opcode = gOpcode::invoke;
	op.dc = dc;
	if (dc)
		dc->AddRef();
	op.parm.invoke = &call;
	submit(op);
	std::unique_lock<std::mutex> lock(mutex);
	completed.wait(lock, [&]() { return done; });
}

void *gRC::thread()
{
	int need_notify = 0;
	int animation_drain = 0;
#ifndef SYNC_PAINT
	while (1)
	{
#else
	while (rp != wp)
	{
#endif
#ifndef SYNC_PAINT
		pthread_mutex_lock(&mutex);
#endif
		if (rp != wp)
		{
			/* make sure the spinner is not displayed when something is painted */
			disableSpinner();

			/* One due animation frame, then service the opcodes that queued while
			   it was presented so a slow frame does not delay each one by a frame.
			   Safe only when the DC's animation target differs from the paint target. */
			if (m_animation_dc && animation_drain == 0) {
				const unsigned long long deadline = m_animation_dc->animationFrameDeadlineUs();
				if (!deadline)
					m_animation_dc = nullptr;
				else if (deadline <= gAnimationNowUs() && m_animation_dc->canStepAnimationBetweenOpcodes()) {
#ifndef SYNC_PAINT
					pthread_mutex_unlock(&mutex);
#endif
					m_animation_dc->renderAnimationFrame();
#ifndef SYNC_PAINT
					pthread_mutex_lock(&mutex);
#endif
					animation_drain = (wp - rp + MAXSIZE) % MAXSIZE;
				}
			}

			gOpcode o(queue[rp++]);
			if (rp == MAXSIZE)
				rp = 0;
			if (animation_drain > 0)
				--animation_drain;
#ifndef SYNC_PAINT
			pthread_mutex_unlock(&mutex);
#endif
			if (o.opcode == gOpcode::shutdown)
				break;
			else if (o.opcode == gOpcode::notify)
				need_notify = 1;
			else if (o.opcode == gOpcode::invoke && !o.dc)
				(*o.parm.invoke)();
			else if (o.opcode == gOpcode::setCompositing)
			{
				m_compositing = o.parm.setCompositing;
				m_compositing->Release();
			}
			else if (o.dc)
			{
				o.dc->exec(&o);
				if (o.dc->animationFrameDeadlineUs())
					m_animation_dc = o.dc;
				else if (m_animation_dc == o.dc)
					m_animation_dc = nullptr;
				// o.dc is a gDC* filled with grabref... so we must release it here
				o.dc->Release();
			}
		}
		else
		{
			if (need_notify)
			{
				need_notify = 0;
				m_notify_pump.send(1);
			}
#ifndef SYNC_PAINT
			while (rp == wp)
			{
				unsigned long long animation_delay_us = 0;
				if (m_animation_dc) {
					const unsigned long long deadline = m_animation_dc->animationFrameDeadlineUs();
					const unsigned long long now = gAnimationNowUs();
					if (!deadline)
						m_animation_dc = nullptr;
					else if (deadline <= now) {
						if (!m_animation_dc->canStepAnimationBetweenOpcodes()) {
							animation_delay_us = 16000;
						} else {
							// Let producers queue while the frame presents.
							pthread_mutex_unlock(&mutex);
							m_animation_dc->renderAnimationFrame();
							pthread_mutex_lock(&mutex);
							animation_drain = (wp - rp + MAXSIZE) % MAXSIZE;
							continue;
						}
					} else
						animation_delay_us = deadline - now;
				}

				/* when the main thread is non-idle for a too long time without any display output,
				   we want to display a spinner. */
				struct timespec timeout = {};
				clock_gettime(CLOCK_REALTIME, &timeout);

				if (m_spinner_enabled || spinnerSuspended())
				{
					timeout.tv_nsec += (m_spinner_dc ? m_spinner_dc->spinnerInterval() : 100) * 1000 * 1000;
					/* yes, this is required. */
					if (timeout.tv_nsec >= 1000 * 1000 * 1000)
					{
						timeout.tv_nsec -= 1000 * 1000 * 1000;
						timeout.tv_sec++;
					}
				}
				else
					timeout.tv_sec += 2;
				if (animation_delay_us) {
					clock_gettime(CLOCK_REALTIME, &timeout);
					const unsigned long long wait_ns = timeout.tv_nsec + std::min(2000000ULL, animation_delay_us) * 1000ULL;
					timeout.tv_sec += wait_ns / 1000000000ULL;
					timeout.tv_nsec = wait_ns % 1000000000ULL;
				}

				int idle = 1;

				if (pthread_cond_timedwait(&cond, &mutex, &timeout) == ETIMEDOUT)
				{
					if (animation_delay_us)
						continue;
					if (eApp && !eApp->isIdle())
					{
						int idle_count = eApp->idleCount();
						if (idle_count == m_prev_idle_count)
							idle = 0;
						else
							m_prev_idle_count = idle_count;
					}
				}

				if (!idle)
				{
					if (spinnerSuspended())
						continue;
					if (!m_spinner_enabled)
					{
						eDebug("[gRC] Warning: Main thread is busy, displaying spinner!");
						std::ofstream dummy("/tmp/doPythonStackTrace");
						dummy.close();
					}
					enableSpinner();
				}
				else
					disableSpinner();
			}
			pthread_mutex_unlock(&mutex);
#endif
		}
	}
#ifndef SYNC_PAINT
	m_animation_dc = nullptr;
	pthread_exit(0);
#endif
	return 0;
}

void gRC::recv_notify(const int &i)
{
	notify();
}

gRC *gRC::getInstance()
{
	return instance;
}

bool gRC::spinnerSuspended() const
{
	return m_spinner_suspended > 0 || (m_spinner_suspend_until && monotonicMs() < m_spinner_suspend_until);
}

void gRC::enableSpinner()
{
	if (spinnerSuspended())
		return;

	if (!m_spinner_dc)
	{
		eDebug("[gRC] enableSpinner Error: No spinner DC!");
		return;
	}

	if (m_spinneronoff)
	{
		gOpcode o;
		o.opcode = m_spinner_enabled ? gOpcode::incrementSpinner : gOpcode::enableSpinner;
		m_spinner_dc->exec(&o);
		o.opcode = gOpcode::flush;
		m_spinner_dc->exec(&o);
	}
	m_spinner_enabled = 1;
}

void gRC::setSpinnerColor(unsigned int color)
{
	if (m_spinner_dc)
		m_spinner_dc->setSpinnerColor(color);
}

void gRC::suspendSpinner()
{
#ifndef SYNC_PAINT
	pthread_mutex_lock(&mutex);
#endif
	++m_spinner_suspended;
	if (m_spinner_enabled)
		disableSpinner();
#ifndef SYNC_PAINT
	pthread_mutex_unlock(&mutex);
#endif
}

void gRC::resumeSpinner(int hold_ms)
{
#ifndef SYNC_PAINT
	pthread_mutex_lock(&mutex);
#endif
	if (m_spinner_suspended > 0)
		--m_spinner_suspended;
	if (hold_ms > 0)
	{
		unsigned long long until = monotonicMs() + (unsigned int)hold_ms;
		if (until > m_spinner_suspend_until)
			m_spinner_suspend_until = until;
	}
#ifndef SYNC_PAINT
	pthread_mutex_unlock(&mutex);
#endif
}

void gRC::disableSpinner()
{
	if (!m_spinner_enabled)
		return;

	if (!m_spinner_dc)
	{
		eDebug("[gRC] disableSpinner Error: No spinner DC!");
		return;
	}

	m_spinner_enabled = 0;

	gOpcode o;
	o.opcode = gOpcode::disableSpinner;
	m_spinner_dc->exec(&o);
	o.opcode = gOpcode::flush;
	m_spinner_dc->exec(&o);
}

static int gPainter_instances;

gPainter::gPainter(gDC *dc, eRect rect) : m_dc(dc), m_rc(gRC::getInstance())
{
	//	ASSERT(!gPainter_instances);
	gPainter_instances++;
	//	begin(rect);
}

gPainter::~gPainter()
{
	end();
	gPainter_instances--;
}

void gPainter::setBackgroundColor(const gColor &color)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setBackgroundColor;
	o.dc = m_dc.grabRef();
	o.parm.setColor = new gOpcode::para::psetColor;
	o.parm.setColor->color = color;

	m_rc->submit(o);
}

void gPainter::setForegroundColor(const gColor &color)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setForegroundColor;
	o.dc = m_dc.grabRef();
	o.parm.setColor = new gOpcode::para::psetColor;
	o.parm.setColor->color = color;

	m_rc->submit(o);
}

void gPainter::setBackgroundColor(const gRGB &color)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setBackgroundColorRGB;
	o.dc = m_dc.grabRef();
	o.parm.setColorRGB = new gOpcode::para::psetColorRGB;
	o.parm.setColorRGB->color = color;

	m_rc->submit(o);
}

void gPainter::setForegroundColor(const gRGB &color)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setForegroundColorRGB;
	o.dc = m_dc.grabRef();
	o.parm.setColorRGB = new gOpcode::para::psetColorRGB;
	o.parm.setColorRGB->color = color;

	m_rc->submit(o);
}

void gPainter::setGradient(const std::vector<gRGB> &colors, uint8_t orientation, bool alphablend, int fullSize)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setGradient;
	o.dc = m_dc.grabRef();
	o.parm.gradient = new gOpcode::para::pgradient;
	o.parm.gradient->colors = colors;
	o.parm.gradient->orientation = orientation;
	o.parm.gradient->alphablend = alphablend;
	o.parm.gradient->fullSize = fullSize;
	m_rc->submit(o);
}

void gPainter::setRadius(int radius, uint8_t edges)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setRadius;
	o.dc = m_dc.grabRef();
	o.parm.radius = new gOpcode::para::pradius;
	o.parm.radius->radius = radius;
	o.parm.radius->edges = edges;
	m_rc->submit(o);
}

void gPainter::setBorder(const gRGB &borderColor, int width)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setBorder;
	o.dc = m_dc.grabRef();
	o.parm.border = new gOpcode::para::pborder;
	o.parm.border->color = borderColor;
	o.parm.border->width = width;
	m_rc->submit(o);
}

void gPainter::setFont(gFont *font)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setFont;
	o.dc = m_dc.grabRef();
	font->AddRef();
	o.parm.setFont = new gOpcode::para::psetFont;
	o.parm.setFont->font = font;

	m_rc->submit(o);
}

void gPainter::renderText(const eRect &pos, const std::string &string, int flags, gRGB bordercolor, int border, int markedpos, const std::shared_ptr<int> &offset, int tabwidth)
{
	if (string.empty())
		return;
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::renderText;
	o.dc = m_dc.grabRef();
	o.parm.renderText = new gOpcode::para::prenderText;
	o.parm.renderText->area = pos;
	o.parm.renderText->text = strdup(string.c_str());
	o.parm.renderText->flags = flags;
	o.parm.renderText->border = border;
	o.parm.renderText->bordercolor = bordercolor;
	o.parm.renderText->markedpos = markedpos;
	o.parm.renderText->offset = offset;
	o.parm.renderText->tabwidth = tabwidth;
	if (markedpos >= 0)
		o.parm.renderText->scrollpos = eSimpleConfig::getInt("config.usage.cursorscroll");
	m_rc->submit(o);
}

void gPainter::renderPara(eTextPara *para, ePoint offset)
{
	if (m_dc->islocked())
		return;
	ASSERT(para);
	gOpcode o;
	o.opcode = gOpcode::renderPara;
	o.dc = m_dc.grabRef();
	o.parm.renderPara = new gOpcode::para::prenderPara;
	o.parm.renderPara->offset = offset;

	para->AddRef();
	o.parm.renderPara->textpara = para;
	m_rc->submit(o);
}

void gPainter::fill(const eRect &area)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::fill;

	o.dc = m_dc.grabRef();
	o.parm.fill = new gOpcode::para::pfillRect;
	o.parm.fill->area = area;
	m_rc->submit(o);
}

void gPainter::fill(const gRegion &region)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::fillRegion;

	o.dc = m_dc.grabRef();
	o.parm.fillRegion = new gOpcode::para::pfillRegion;
	o.parm.fillRegion->region = region;
	m_rc->submit(o);
}

void gPainter::clear()
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::clear;
	o.dc = m_dc.grabRef();
	o.parm.fill = new gOpcode::para::pfillRect;
	o.parm.fill->area = eRect();
	m_rc->submit(o);
}

void gPainter::blitScale(gPixmap *pixmap, const eRect &pos, const eRect &clip, int flags, int aflags)
{
	blit(pixmap, pos, clip, flags | aflags);
}

void gPainter::blit(gPixmap *pixmap, ePoint pos, const eRect &clip, int flags)
{
	blit(pixmap, eRect(pos, eSize()), clip, flags);
}

std::atomic<unsigned long long> gContentTransition::liveBytes{0};
std::atomic<unsigned long long> gContentTransition::limitBytes{32ULL * 1024 * 1024};

std::shared_ptr<gContentTransition> gContentTransition::reserve(unsigned long long bytes)
{
	unsigned long long live = liveBytes.load();
	do {
		const unsigned long long limit = limitBytes.load();
		if (!bytes || bytes > limit || live > limit - bytes)
			return {};
	} while (!liveBytes.compare_exchange_weak(live, live + bytes));
	try {
		auto result = std::make_shared<gContentTransition>();
		result->bytes = bytes;
		return result;
	} catch (...) {
		liveBytes -= bytes;
		return {};
	}
}

gContentTransition::~gContentTransition()
{
	liveBytes -= bytes;
}

void gPainter::blitTransition(std::shared_ptr<gContentTransition> content, const eRect& position, float progress)
{
	if (m_dc->islocked() || !content || !content->after)
		return;
	gOpcode opcode;
	opcode.opcode = gOpcode::blitTransition;
	opcode.dc = m_dc.grabRef();
	opcode.parm.blitTransition = new gOpcode::para::pblitTransition{content, position, progress};
	m_rc->submit(opcode);
}

void gPainter::blit(gPixmap *pixmap, const eRect &pos, const eRect &clip, int flags)
{
	if (m_dc->islocked())
		return;
	gOpcode o;

	ASSERT(pixmap);

	o.opcode = gOpcode::blit;
	o.dc = m_dc.grabRef();
	pixmap->AddRef();
	o.parm.blit = new gOpcode::para::pblit;
	o.parm.blit->pixmap = pixmap;
	o.parm.blit->clip = clip;
	o.parm.blit->flags = flags;
	o.parm.blit->position = pos;
	m_rc->submit(o);
}

void gPainter::drawRectangle(const eRect &area, bool useNew) {
	if ( m_dc->islocked() )
		return;
	gOpcode o;
	o.opcode=gOpcode::rectangle;
	o.dc = m_dc.grabRef();
	o.parm.rectangle = new gOpcode::para::prectangle;
	o.parm.rectangle->area = area;
	o.parm.rectangle->useNew = useNew;
	m_rc->submit(o);
}

void gPainter::setPalette(gRGB *colors, int start, int len)
{
	if (m_dc->islocked())
		return;
	if (len <= 0)
		return;
	ASSERT(colors);
	gOpcode o;
	o.opcode = gOpcode::setPalette;
	o.dc = m_dc.grabRef();
	gPalette *p = new gPalette;

	o.parm.setPalette = new gOpcode::para::psetPalette;
	p->data = new gRGB[static_cast<size_t>(len)];

	memcpy(static_cast<void *>(p->data), colors, len * sizeof(gRGB));
	p->start = start;
	p->colors = len;
	o.parm.setPalette->palette = p;
	m_rc->submit(o);
}

void gPainter::setPalette(gPixmap *source)
{
	ASSERT(source);
	setPalette(source->surface->clut.data, source->surface->clut.start, source->surface->clut.colors);
}

void gPainter::mergePalette(gPixmap *target)
{
	if (m_dc->islocked())
		return;
	ASSERT(target);
	gOpcode o;
	o.opcode = gOpcode::mergePalette;
	o.dc = m_dc.grabRef();
	target->AddRef();
	o.parm.mergePalette = new gOpcode::para::pmergePalette;
	o.parm.mergePalette->target = target;
	m_rc->submit(o);
}

void gPainter::line(ePoint start, ePoint end)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::line;
	o.dc = m_dc.grabRef();
	o.parm.line = new gOpcode::para::pline;
	o.parm.line->start = start;
	o.parm.line->end = end;
	m_rc->submit(o);
}

void gPainter::setOffset(ePoint val)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setOffset;
	o.dc = m_dc.grabRef();
	o.parm.setOffset = new gOpcode::para::psetOffset;
	o.parm.setOffset->rel = 0;
	o.parm.setOffset->value = val;
	m_rc->submit(o);
}

void gPainter::moveOffset(ePoint rel)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setOffset;
	o.dc = m_dc.grabRef();
	o.parm.setOffset = new gOpcode::para::psetOffset;
	o.parm.setOffset->rel = 1;
	o.parm.setOffset->value = rel;
	m_rc->submit(o);
}

void gPainter::resetOffset()
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setOffset;
	o.dc = m_dc.grabRef();
	o.parm.setOffset = new gOpcode::para::psetOffset;
	o.parm.setOffset->rel = 0;
	o.parm.setOffset->value = ePoint(0, 0);
	m_rc->submit(o);
}

void gPainter::resetClip(const gRegion &region)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::setClip;
	o.dc = m_dc.grabRef();
	o.parm.clip = new gOpcode::para::psetClip;
	o.parm.clip->region = region;
	m_rc->submit(o);
}

void gPainter::clip(const gRegion &region)
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::addClip;
	o.dc = m_dc.grabRef();
	o.parm.clip = new gOpcode::para::psetClip;
	o.parm.clip->region = region;
	m_rc->submit(o);
}

void gPainter::clippop()
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::popClip;
	o.dc = m_dc.grabRef();
	m_rc->submit(o);
}

void gPainter::waitVSync()
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::waitVSync;
	o.dc = m_dc.grabRef();
	m_rc->submit(o);
}

void gPainter::flip()
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::flip;
	o.dc = m_dc.grabRef();
	m_rc->submit(o);
}

void gPainter::notify()
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::notify;
	o.dc = m_dc.grabRef();
	m_rc->submit(o);
}

void gPainter::setCompositing(gCompositingData *comp)
{
	gOpcode o;
	o.opcode = gOpcode::setCompositing;
	o.dc = 0;
	o.parm.setCompositing = comp;
	comp->AddRef(); /* will be freed in ::thread */
	m_rc->submit(o);
}

void gPainter::flush()
{
	if (m_dc->islocked())
		return;
	gOpcode o;
	o.opcode = gOpcode::flush;
	o.dc = m_dc.grabRef();
	m_rc->submit(o);
}

void gPainter::end()
{
	if (m_dc->islocked())
		return;
}

void gPainter::startAnimation(gAnimationSpec spec)
{
	// Complete immediately if the DC cannot run the animation.
	if (m_dc->islocked() || !m_dc->supportsAnimation(spec.kind))
	{
		if (spec.completion)
			spec.completion->done = true;
		return;
	}
	auto queuedSpec = std::make_unique<gAnimationSpec>(std::move(spec));
	gOpcode o;
	o.opcode = gOpcode::startAnimation;
	o.dc = m_dc.grabRef();
	o.parm.animationSpec = queuedSpec.release();
	m_rc->submit(o);
}

void gPainter::sendShow(ePoint point, eSize size, int animation, int durationMs)
{
	sendWindowAnimation(true, point, size, animation, durationMs, {});
}

void gPainter::sendHide(ePoint point, eSize size, int animation, int durationMs)
{
	sendWindowAnimation(false, point, size, animation, durationMs, {});
}

void gPainter::sendWindowAnimation(bool show, ePoint point, eSize size, int animation, int durationMs, gAnimationToken completion)
{
	gAnimationSpec spec;
	spec.kind = gAnimationKind::Window;
	spec.completion = completion;
	spec.window.rect = eRect(point, size);
	spec.window.show = show;
	spec.window.style = animation;
	spec.window.durationMs = durationMs;
	startAnimation(std::move(spec));
}

void gPainter::sendListboxAnimation(gAnimationSelectionSpec selection)
{
	startAnimation(gAnimationSpec{
		.kind = gAnimationKind::Selection, .selection = std::move(selection)});
}

void gPainter::sendListboxAnimationCancel(unsigned long long source)
{
	gAnimationSpec spec;
	spec.kind = gAnimationKind::Selection;
	spec.selection.cancel = true;
	spec.selection.source = source;
	startAnimation(std::move(spec));
}

gDC::gDC()
{
	m_spinner_pic = 0;
	m_border_width = 0;
	m_radius = 0;
	m_radius_edges = 0;
	m_gradient_orientation = 0;
	m_gradient_alphablend = false;
	m_gradient_fullSize = 0;
}

gDC::gDC(gPixmap *pixmap) : gDC()
{
	m_pixmap = pixmap;
}

ePtr<gDC> gDC::createSnapshotDC(const eSize& size, ePtr<gPixmap>& image) {
	image = new gPixmap(size, 32, gPixmap::accelAlways);
	return new gDC(image);
}

void gDC::swapDrawState(gDC& other) {
	std::swap(m_pixmap, other.m_pixmap);
	std::swap(m_foreground_color, other.m_foreground_color);
	std::swap(m_background_color, other.m_background_color);
	std::swap(m_foreground_color_rgb, other.m_foreground_color_rgb);
	std::swap(m_background_color_rgb, other.m_background_color_rgb);
	std::swap(m_current_font, other.m_current_font);
	std::swap(m_current_offset, other.m_current_offset);
	std::swap(m_gradient_colors, other.m_gradient_colors);
	std::swap(m_gradient_orientation, other.m_gradient_orientation);
	std::swap(m_gradient_alphablend, other.m_gradient_alphablend);
	std::swap(m_gradient_fullSize, other.m_gradient_fullSize);
	std::swap(m_radius, other.m_radius);
	std::swap(m_radius_edges, other.m_radius_edges);
	std::swap(m_border_color, other.m_border_color);
	std::swap(m_border_width, other.m_border_width);
	std::swap(m_clip_stack, other.m_clip_stack);
	// gRegion has no move operations: std::swap would copy the rectangles.
	m_current_clip.rects.swap(other.m_current_clip.rects);
	std::swap(m_current_clip.extends, other.m_current_clip.extends);
}

gDC::~gDC()
{
	delete[] m_spinner_pic;
}

void gDC::discardOpcode(const gOpcode *o)
{
	switch (o->opcode)
	{
	case gOpcode::blitTransition:
		delete o->parm.blitTransition;
		break;
	case gOpcode::renderText:
		if (o->parm.renderText->text)
			free(o->parm.renderText->text);
		delete o->parm.renderText;
		break;
	case gOpcode::renderPara:
		o->parm.renderPara->textpara->Release();
		delete o->parm.renderPara;
		break;
	case gOpcode::setFont:
		o->parm.setFont->font->Release();
		delete o->parm.setFont;
		break;
	case gOpcode::fill:
	case gOpcode::clear:
		delete o->parm.fill;
		break;
	case gOpcode::fillRegion:
		delete o->parm.fillRegion;
		break;
	case gOpcode::blit:
		if (o->parm.blit->pixmap)
			o->parm.blit->pixmap->Release();
		delete o->parm.blit;
		break;
	case gOpcode::gradient:
	case gOpcode::setGradient:
		delete o->parm.gradient;
		break;
	case gOpcode::rectangle:
		delete o->parm.rectangle;
		break;
	case gOpcode::setPalette:
		delete[] o->parm.setPalette->palette->data;
		delete o->parm.setPalette->palette;
		delete o->parm.setPalette;
		break;
	case gOpcode::mergePalette:
		o->parm.mergePalette->target->Release();
		delete o->parm.mergePalette;
		break;
	case gOpcode::line:
		delete o->parm.line;
		break;
	case gOpcode::setBackgroundColor:
	case gOpcode::setForegroundColor:
		delete o->parm.setColor;
		break;
	case gOpcode::setBackgroundColorRGB:
	case gOpcode::setForegroundColorRGB:
		delete o->parm.setColorRGB;
		break;
	case gOpcode::setRadius:
		delete o->parm.radius;
		break;
	case gOpcode::setBorder:
		delete o->parm.border;
		break;
	case gOpcode::setOffset:
		delete o->parm.setOffset;
		break;
	case gOpcode::setClip:
	case gOpcode::addClip:
		delete o->parm.clip;
		break;
	case gOpcode::startAnimation:
		if (o->parm.animationSpec->completion)
			o->parm.animationSpec->completion->done = true;
		delete o->parm.animationSpec;
		break;
	case gOpcode::popClip:
	case gOpcode::flush:
	case gOpcode::waitVSync:
	case gOpcode::flip:
	case gOpcode::notify:
	case gOpcode::enableSpinner:
	case gOpcode::disableSpinner:
	case gOpcode::incrementSpinner:
	case gOpcode::shutdown:
	case gOpcode::setCompositing:
		break;
	}
}

// Start of the UTF-8 character at pos, so a cut never splits a character.
static size_t utf8CharStart(const std::string &str, size_t pos)
{
	while (pos > 0 && (str[pos] & 0xC0) == 0x80)
		pos--;
	return pos;
}

// One unwrapped line, laid out as renderText draws text without border or marking.
static ePtr<eTextPara> layoutLine(const std::string &str, const gFont *textFont, int tabwidth, const eRect &area)
{
	ePtr<eTextPara> para = new eTextPara(area);
	para->setFont(textFont, tabwidth);
	para->renderString(str.c_str(), 0);
	return para;
}

std::string shortenWithEllipsis(const std::string &text, const gFont *textFont, int tabwidth, const eRect &area, ePtr<eTextPara> *laidOut)
{
	const std::string ellipsis = reinterpret_cast<const char *>(u8"…");
	const int w = area.width();
	ePtr<eTextPara> para = layoutLine(text, textFont, tabwidth, area);
	auto result = [&](std::string shortened) {
		if (laidOut)
			*laidOut = para;
		return shortened;
	};
	const int textWidth = para->getBoundBox().width();
	if (textWidth <= w)
		return result(text);

	const std::vector<size_t> offsets = eTextPara::characterBoundaries(text.c_str());
	const std::vector<int> widths = para->prefixWidths();
	auto measure = [&](size_t length) {
		para = layoutLine(text.substr(0, length) + ellipsis, textFont, tabwidth, area);
		return para->getBoundBox().width();
	};
	if (offsets.size() != widths.size() || offsets.size() < 2)
	{
		// Characters do not match the layout: shorten one character at a time.
		size_t len = utf8CharStart(text, text.size() * w / textWidth);
		while (len > 0 && measure(len) > w)
			len = utf8CharStart(text, len - 1);
		if (len == 0)
			measure(0);
		return result(text.substr(0, len) + ellipsis);
	}

	const int last = int(widths.size()) - 2; // the whole text does not fit
	// Joining can make a letter narrower once another follows it, or two for
	// a lam-alef ligature, so in joining scripts (U+0600 to U+07FF: Arabic,
	// Syriac, N'Ko) the two candidates past one too wide can fit again.
	const int joiningReach = text.find_first_of("\xD8\xD9\xDA\xDB\xDC\xDD\xDE\xDF") != std::string::npos ? 2 : 0;
	bool tabs = false;
	std::vector<int> lineBreaks;
	for (int k = 0; k <= last; ++k)
	{
		// Ends with the character: skipped \r and color codes come before it.
		const std::string_view c(text.data() + offsets[k], offsets[k + 1] - offsets[k]);
		if (c.ends_with("\t") || c.ends_with("\\t"))
			tabs = true;
		else if (c.ends_with("\n") || c.ends_with("\\n") || c.ends_with("\xC2\x85") || c.ends_with("\xC2\x8A") ||
				 c.ends_with("\xE2\x80\xA9") || c.ends_with("\xEE\x82\x8A"))
			lineBreaks.push_back(k);
	}
	if (tabs || !lineBreaks.empty() || para->hasMixedDirections())
	{
		// Tabs advance the pen without a glyph in prefixWidths, line breaks
		// reset it, and logical prefixes of mixed runs are not contiguous in
		// the full layout. Lines before the first one too wide stay whole, so
		// search that line by layout.
		int begin = 0, end = last;
		size_t keptLines = 0;
		eRect kept; // lines start at different bearings
		for (int lineBreak : lineBreaks)
		{
			kept |= layoutLine(text.substr(offsets[begin], offsets[lineBreak] - offsets[begin]), textFont, tabwidth, area)->getBoundBox();
			if (kept.width() > w)
			{
				end = lineBreak - 1;
				break;
			}
			++keptLines;
			begin = lineBreak + 1;
		}
		// Longest candidate in [lo, hi] that fits, or -1 if none does.
		auto longestFit = [&](int lo, int hi) {
			int found = -1;
			ePtr<eTextPara> best;
			auto fitsAt = [&](int k) {
				if (measure(offsets[k]) > w)
					return false;
				found = k;
				best = para;
				return true;
			};
			for (const int top = hi;;)
			{
				while (lo < hi)
				{
					const int mid = (lo + hi + 1) / 2;
					if (fitsAt(mid))
						lo = mid;
					else
						hi = mid - 1;
				}
				const int reach = std::min(top, lo + 1 + joiningReach);
				int next = lo + 2;
				while (next <= reach && !fitsAt(next))
					++next;
				if (next > reach)
					break;
				lo = next;
				hi = top;
			}
			if (found != lo && !fitsAt(lo))
				return -1;
			para = best;
			return lo;
		};
		// The ellipsis can overflow even right after the kept lines (their
		// bearings, or an ellipsis wider than a line): end an earlier line.
		int k;
		while ((k = longestFit(begin, std::max(begin, end))) < 0 && keptLines > 0)
		{
			end = begin - 1;
			begin = --keptLines > 0 ? lineBreaks[keptLines - 1] + 1 : 0;
		}
		return result(text.substr(0, offsets[std::max(k, 0)]) + ellipsis);
	}

	const eRect ellipsisBox = layoutLine(ellipsis, textFont, tabwidth, area)->getBoundBox();
	const int ellipsisWidth = ellipsisBox.width();
	// Longest prefix that fits with the ellipsis. Estimate each prefix from
	// the full layout plus the ellipsis' share of the last measured layout,
	// then confirm by laying it out.
	int error = ellipsisBox.right() - area.left(); // from the pen position
	auto fits = [&](int k) {
		const int actual = measure(offsets[k]);
		// A prefix that does not fit may end in a tab or line break: keep
		// the error of fitting ones only.
		if (actual <= w)
			error = actual - widths[k];
		return actual <= w;
	};
	auto estimate = [&](int below) {
		int k = below;
		while (k > 0 && widths[k] + error > w)
			--k;
		return k;
	};
	auto extends = [&](int next) { return next <= last && widths[next] + error <= w + ellipsisWidth && fits(next); };
	auto firstExtending = [&](int from, int to) {
		for (int next = from; next <= to; ++next)
			if (extends(next))
				return next;
		return -1;
	};
	int k = estimate(last);
	bool fit = fits(k);
	const ePtr<eTextPara> measured = para; // the probes below lay out longer candidates
	if (const int next = fit ? -1 : firstExtending(k + 1, k + joiningReach); next >= 0)
	{
		k = next;
		fit = true;
	}
	if (fit)
	{
		ePtr<eTextPara> best = para;
		// Kerning or shaping against the ellipsis can let one more character fit.
		for (int next; (next = firstExtending(k + 1, k + 1 + joiningReach)) >= 0;)
		{
			best = para;
			k = next;
		}
		para = best;
		return result(text.substr(0, offsets[k]) + ellipsis);
	}
	if (k == 0)
		para = measured;
	while (k > 0)
	{
		k = estimate(k - 1);
		if (fits(k))
			break;
	}
	return result(text.substr(0, offsets[k]) + ellipsis);
}

void gDC::exec(const gOpcode *o)
{
	switch (o->opcode)
	{
	case gOpcode::setBackgroundColor:
		m_background_color = o->parm.setColor->color;
		m_background_color_rgb = getRGB(m_background_color);
		delete o->parm.setColor;
		break;
	case gOpcode::setForegroundColor:
		m_foreground_color = o->parm.setColor->color;
		m_foreground_color_rgb = getRGB(m_foreground_color);
		delete o->parm.setColor;
		break;
	case gOpcode::setBackgroundColorRGB:
		if (m_pixmap->needClut())
			m_background_color = m_pixmap->surface->clut.findColor(o->parm.setColorRGB->color);
		m_background_color_rgb = o->parm.setColorRGB->color;
		delete o->parm.setColorRGB;
		break;
	case gOpcode::setForegroundColorRGB:
		if (m_pixmap->needClut())
			m_foreground_color = m_pixmap->surface->clut.findColor(o->parm.setColorRGB->color);
		m_foreground_color_rgb = o->parm.setColorRGB->color;
		delete o->parm.setColorRGB;
		break;
	case gOpcode::setFont:
		m_current_font = o->parm.setFont->font;
		o->parm.setFont->font->Release();
		delete o->parm.setFont;
		break;
	case gOpcode::setGradient:
		m_gradient_colors = o->parm.gradient->colors;
		m_gradient_orientation = o->parm.gradient->orientation;
		m_gradient_alphablend = o->parm.gradient->alphablend;
		m_gradient_fullSize = o->parm.gradient->fullSize;
		delete o->parm.gradient;
		break;
	case gOpcode::setRadius:
		m_radius = o->parm.radius->radius;
		m_radius_edges = o->parm.radius->edges;
		delete o->parm.radius;
		break;
	case gOpcode::setBorder:
		m_border_color = o->parm.border->color;
		m_border_width = o->parm.border->width;
		delete o->parm.border;
		break;
	case gOpcode::renderText:
	{
		ePtr<eTextPara> para;
		bool laidOutText = false;
		int flags = o->parm.renderText->flags;
		int border = o->parm.renderText->border;
		int markedpos = o->parm.renderText->markedpos;
		int scrollpos = o->parm.renderText->scrollpos;
		if (markedpos != -1)
			border = 0;
		ASSERT(m_current_font);

		if (flags & gPainter::RT_ELLIPSIS)
		{
			if (flags & gPainter::RT_WRAP) // Remove wrap
				flags -= gPainter::RT_WRAP;
			std::string text = o->parm.renderText->text;
			ePtr<eTextPara> laidOut;
			if (std::string shortened = shortenWithEllipsis(text, m_current_font, o->parm.renderText->tabwidth, o->parm.renderText->area, &laidOut);
				shortened != text)
			{
				free(o->parm.renderText->text);
				o->parm.renderText->text = strdup(shortened.c_str());
			}
			// The measured line is what renderString would lay out again.
			if (!border && markedpos == -1)
			{
				para = laidOut;
				laidOutText = true;
			}
		}
		if (!laidOutText)
		{
			para = new eTextPara(o->parm.renderText->area);
			para->setFont(m_current_font, o->parm.renderText->tabwidth);
			para->renderString(o->parm.renderText->text, (flags & gPainter::RT_WRAP) ? RS_WRAP : 0, border, markedpos);
		}

		if (o->parm.renderText->text)
			free(o->parm.renderText->text);
		if (o->parm.renderText->offset)
			para->setTextOffset(*o->parm.renderText->offset);
		if (flags & gPainter::RT_HALIGN_LEFT)
			para->realign(eTextPara::dirLeft, markedpos, scrollpos);
		else if (flags & gPainter::RT_HALIGN_RIGHT)
			para->realign(eTextPara::dirRight, markedpos, scrollpos);
		else if (flags & gPainter::RT_HALIGN_CENTER)
			para->realign((flags & gPainter::RT_WRAP) ? eTextPara::dirCenter : eTextPara::dirCenterIfFits, markedpos, scrollpos);
		else if (flags & gPainter::RT_HALIGN_BLOCK)
			para->realign(eTextPara::dirBlock, markedpos, scrollpos);
		else
			para->realign(eTextPara::dirBidi, markedpos, scrollpos);
		if (o->parm.renderText->offset)
			*o->parm.renderText->offset = para->getTextOffset();

		ePoint offset = m_current_offset;

		if (o->parm.renderText->flags & gPainter::RT_VALIGN_CENTER)
		{
			eRect bbox = para->getBoundBox();
			int vcentered_top = o->parm.renderText->area.top() + ((o->parm.renderText->area.height() - bbox.height()) / 2);
			int correction = vcentered_top - bbox.top();
			// Only center if it fits, don't push text out the top
			if ((correction > 0) || (para->getLineCount() == 1))
			{
				offset += ePoint(0, correction);
			}
		}
		else if (o->parm.renderText->flags & gPainter::RT_VALIGN_BOTTOM)
		{
			eRect bbox = para->getBoundBox();
			int correction = o->parm.renderText->area.height() - bbox.height() - 2;
			offset += ePoint(0, correction);
		}
		if (markedpos != -1 || flags & gPainter::RT_UNDERLINE)
		{
			int glyphs = para->size();
			int left = 0, width = 0;
			int top = o->parm.renderText->area.top();
			int height = fontRenderClass::getInstance()->getLineHeight(*m_current_font);
			eRect bbox;
			std::vector<eRect> selection;
			if (markedpos == -2)
			{
				if (glyphs > 0)
				{
					// FIXME: Mark each line of text, not the whole rectangle.
					// (Currently no multiline text is all marked.)
					bbox = para->getBoundBox();
					left = bbox.left();
					width = bbox.width();
					if (height < bbox.height())
						height = bbox.height();
				}
			}
			else if (markedpos >= 0)
			{
				int length = markedpos > 0xFFFF ? markedpos >> 16 : 1;
				int position = markedpos & 0xFFFF;
				selection = para->getSelectionBoxes(position, length);
			}
			else if(flags & gPainter::RT_UNDERLINE)
			{
				if (glyphs > 0)
				{
					bbox = para->getBoundBox();
					left = bbox.left();
					width = bbox.width();
					top = height - 1;
					height = 1;
				}
			}

			if (width)
				selection.push_back(eRect(left, top, width, height));
			for (const auto &selected : selection)
			{
				int rowTop = top;
				while (height > 0 && rowTop + height <= selected.top())
					rowTop += height;
				bbox = eRect(selected.left(), rowTop, selected.width(), height);
				bbox.moveBy(offset);
				eRect area = o->parm.renderText->area;
				area.moveBy(offset);
				gRegion clip = m_current_clip & bbox & area;
				fillTextBackground(clip);
			}
		}

		para->setBlend(flags & gPainter::RT_BLEND);

		if (border)
		{
			para->blit(*this, offset, m_background_color_rgb, o->parm.renderText->bordercolor, true);
			para->blit(*this, offset, o->parm.renderText->bordercolor, m_foreground_color_rgb);
		}
		else
		{
			para->blit(*this, offset, m_background_color_rgb, m_foreground_color_rgb, false, markedpos != -1);
		}
		delete o->parm.renderText;
		break;
	}
	case gOpcode::renderPara:
	{
		o->parm.renderPara->textpara->blit(*this, o->parm.renderPara->offset + m_current_offset, m_background_color_rgb, m_foreground_color_rgb);
		o->parm.renderPara->textpara->Release();
		delete o->parm.renderPara;
		break;
	}
	case gOpcode::fill:
	{
		eRect area = o->parm.fill->area;
		area.moveBy(m_current_offset);
		gRegion clip = m_current_clip & area;
		if (m_pixmap->needClut())
			m_pixmap->fill(clip, m_foreground_color);
		else
			m_pixmap->fill(clip, m_foreground_color_rgb);
		delete o->parm.fill;
		break;
	}
	case gOpcode::fillRegion:
	{
		o->parm.fillRegion->region.moveBy(m_current_offset);
		gRegion clip = m_current_clip & o->parm.fillRegion->region;
		if (m_pixmap->needClut())
			m_pixmap->fill(clip, m_foreground_color);
		else
			m_pixmap->fill(clip, m_foreground_color_rgb);
		delete o->parm.fillRegion;
		break;
	}
	case gOpcode::clear:
		if (m_pixmap->needClut())
			m_pixmap->fill(m_current_clip, m_background_color);
		else
			m_pixmap->fill(m_current_clip, m_background_color_rgb);
		delete o->parm.fill;
		break;
	case gOpcode::blitTransition:
	{
		const auto& content = o->parm.blitTransition->content;
		eRect position = o->parm.blitTransition->position;
		position.moveBy(m_current_offset);
		if (content && content->after)
			m_pixmap->blit(*content->after, position, m_current_clip, content->radius, content->edges, gPixmap::blitScale | content->blitFlags);
		delete o->parm.blitTransition;
		break;
	}
	case gOpcode::blit:
	{
#ifdef GFX_DEBUG_DRAWRECT
		Stopwatch s;
#endif
		gRegion clip;
		// this code should be checked again but i'm too tired now

		o->parm.blit->position.moveBy(m_current_offset);

		if (o->parm.blit->clip.valid())
		{
			o->parm.blit->clip.moveBy(m_current_offset);
			clip.intersect(gRegion(o->parm.blit->clip), m_current_clip);
		}
		else
			clip = m_current_clip;
		if (!o->parm.blit->pixmap->surface->transparent)
			o->parm.blit->flags &=~(gPixmap::blitAlphaTest|gPixmap::blitAlphaBlend);
		m_pixmap->blit(*o->parm.blit->pixmap, o->parm.blit->position, clip, m_radius, m_radius_edges, o->parm.blit->flags);
#ifdef GFX_DEBUG_DRAWRECT
		if(m_radius)
		{
			s.stop();
			FILE *handle = fopen("/tmp/drawRectangle.perf", "a");
			if (handle) {
				fprintf(handle, "%dx%dx%d|%u\n", o->parm.blit->pixmap->size().width(), o->parm.blit->pixmap->size().height(),o->parm.blit->pixmap->surface->bpp, s.elapsed_us());
				fclose(handle);
			}
		}
#endif
		m_radius = 0;
		m_radius_edges = 0;
		o->parm.blit->pixmap->Release();
		delete o->parm.blit;
		break;
	}
	case gOpcode::rectangle:
	{
#ifdef GFX_DEBUG_DRAWRECT
		Stopwatch s;
#endif
		o->parm.rectangle->area.moveBy(m_current_offset);
		gRegion clip = m_current_clip & o->parm.rectangle->area;
		m_pixmap->drawRectangle(clip, o->parm.rectangle->area, m_background_color_rgb, m_border_color, m_border_width, m_gradient_colors, m_gradient_orientation, m_radius, m_radius_edges, m_gradient_alphablend, m_gradient_fullSize, o->parm.rectangle->useNew);
		m_border_width = 0;
		m_radius = 0;
		m_radius_edges = 0;
		m_gradient_orientation = 0;
		m_gradient_fullSize = 0;
		m_gradient_alphablend = false;
		m_gradient_colors.clear();
#ifdef GFX_DEBUG_DRAWRECT
		s.stop();
		FILE *handle = fopen("/tmp/drawRectangle.perf", "a");
		if (handle) {
			eRect area = o->parm.rectangle->area;
			fprintf(handle, "%dx%dx%dx%d|%u\n", area.left(), area.top(), area.width(), area.height(), s.elapsed_us());
			fclose(handle);
		}
#endif
		delete o->parm.rectangle;
		break;
	}
	case gOpcode::setPalette:
		if (o->parm.setPalette->palette->start > m_pixmap->surface->clut.colors)
			o->parm.setPalette->palette->start = m_pixmap->surface->clut.colors;
		if (o->parm.setPalette->palette->colors > (m_pixmap->surface->clut.colors - o->parm.setPalette->palette->start))
			o->parm.setPalette->palette->colors = m_pixmap->surface->clut.colors - o->parm.setPalette->palette->start;
		if (o->parm.setPalette->palette->colors)
			memcpy(static_cast<void *>(m_pixmap->surface->clut.data + o->parm.setPalette->palette->start), o->parm.setPalette->palette->data, o->parm.setPalette->palette->colors * sizeof(gRGB));

		delete[] o->parm.setPalette->palette->data;
		delete o->parm.setPalette->palette;
		delete o->parm.setPalette;
		break;
	case gOpcode::mergePalette:
		m_pixmap->mergePalette(*o->parm.mergePalette->target);
		o->parm.mergePalette->target->Release();
		delete o->parm.mergePalette;
		break;
	case gOpcode::line:
	{
		ePoint start = o->parm.line->start + m_current_offset, end = o->parm.line->end + m_current_offset;
		if (m_pixmap->needClut())
			m_pixmap->line(m_current_clip, start, end, m_foreground_color);
		else
			m_pixmap->line(m_current_clip, start, end, m_foreground_color_rgb);
		delete o->parm.line;
		break;
	}
	case gOpcode::addClip:
		m_clip_stack.push(m_current_clip);
		o->parm.clip->region.moveBy(m_current_offset);
		m_current_clip &= o->parm.clip->region;
		delete o->parm.clip;
		break;
	case gOpcode::setClip:
		o->parm.clip->region.moveBy(m_current_offset);
		m_current_clip.intersect(o->parm.clip->region, eRect(ePoint(0, 0), m_pixmap->size()));
		delete o->parm.clip;
		break;
	case gOpcode::popClip:
		if (!m_clip_stack.empty())
		{
			m_current_clip = m_clip_stack.top();
			m_clip_stack.pop();
		}
		break;
	case gOpcode::setOffset:
		if (o->parm.setOffset->rel)
			m_current_offset += o->parm.setOffset->value;
		else
			m_current_offset = o->parm.setOffset->value;
		delete o->parm.setOffset;
		break;
	case gOpcode::waitVSync:
		break;
	case gOpcode::flip:
		break;
	case gOpcode::flush:
		break;
	case gOpcode::startAnimation:
		if (o->parm.animationSpec->completion)
			o->parm.animationSpec->completion->done = true;
		delete o->parm.animationSpec;
		break;
	case gOpcode::enableSpinner:
		enableSpinner();
		break;
	case gOpcode::disableSpinner:
		disableSpinner();
		break;
	case gOpcode::incrementSpinner:
		incrementSpinner();
		break;
	default:
		eFatal("[gRC] gDC Error: Illegal opcode %d, expect memory leak!", o->opcode);
	}
}

void gDC::fillTextBackground(const gRegion &clip)
{
	if (m_pixmap->needClut())
		m_pixmap->fill(clip, m_foreground_color);
	else
		m_pixmap->fill(clip, m_foreground_color_rgb);
}

// Base implementation for software fallback
void gDC::renderGlyph(const ePoint &pos, gPixmap *glyph_mask, const gRGB &color, const gRegion *textClip, uint64_t atlasKey)
{
}

gRGB gDC::getRGB(gColor col)
{
	if ((!m_pixmap) || (!m_pixmap->surface->clut.data))
		return gRGB(col, col, col);
	if (col < 0)
	{
		eFatal("[gRC] gDC Error: getRGB transp!");
		return gRGB(0, 0, 0, 0xFF);
	}
	return m_pixmap->surface->clut.data[col];
}

void gDC::enableSpinner()
{
	if (m_nativeSpinner)
	{
		drawNativeSpinner();
		return;
	}
	ASSERT(m_spinner_saved_HD);
	ASSERT(m_spinner_saved_FHD);

	/* save the background to restore it later. We need to negative position because we want to blit from the middle of the screen. */
	m_spinner_saved_FHD->blit(*m_pixmap, eRect(-m_spinner_pos_FHD.topLeft(), eSize()), gRegion(eRect(ePoint(0, 0), m_spinner_saved_FHD->size())), 0, 0 ,0);
	m_spinner_saved_HD->blit(*m_pixmap, eRect(-m_spinner_pos_HD.topLeft(), eSize()), gRegion(eRect(ePoint(0, 0), m_spinner_saved_HD->size())), 0, 0 ,0);

	incrementSpinner();
}

void gDC::disableSpinner()
{
	if (m_nativeSpinner)
	{
		if (m_nativeSpinnerVisible && m_pixmap && size() == m_nativeSpinnerScreen && !islocked())
			m_pixmap->blit(*m_nativeSpinnerSaved, eRect(m_nativeSpinnerRect.topLeft(), eSize()), gRegion(m_nativeSpinnerRect), 0, 0, 0);
		m_nativeSpinnerVisible = false;
		return;
	}
	ASSERT(m_spinner_saved_HD);
	ASSERT(m_spinner_saved_FHD);

	/* restore background */
	if (size().width() == 1920)
		m_pixmap->blit(*m_spinner_saved_FHD, eRect(m_spinner_pos_FHD.topLeft(), eSize()), gRegion(m_spinner_pos_FHD), 0, 0, 0);
	else
		m_pixmap->blit(*m_spinner_saved_HD, eRect(m_spinner_pos_HD.topLeft(), eSize()), gRegion(m_spinner_pos_HD), 0, 0, 0);
}

void gDC::incrementSpinner()
{
	if (m_nativeSpinner)
	{
		drawNativeSpinner();
		return;
	}
	ASSERT(m_spinner_saved_HD);
	ASSERT(m_spinner_saved_FHD);

	static int blub;
	blub++;

#if 0
	int i;

	for (i = 0; i < 5; ++i)
	{
		int x = i * 20 + m_spinner_pos_HD.left();
		int y = m_spinner_pos_HD.top();

		int col = ((blub - i) * 30) % 256;

		m_pixmap->fill(eRect(x, y, 10, 10), gRGB(col, col, col));
	}
#endif

	if (size().width() == 1920)
	{
		m_spinner_temp_FHD->blit(*m_spinner_saved_FHD, eRect(0, 0, 0, 0), eRect(ePoint(0, 0), m_spinner_pos_FHD.size()), 0, 0, 0);

		if (m_spinner_pic[m_spinner_i])
			m_spinner_temp_FHD->blit(*m_spinner_pic[m_spinner_i], eRect(0, 0, 0, 0), eRect(ePoint(0, 0), m_spinner_pos_FHD.size()), 0, 0, gPixmap::blitAlphaBlend);

		m_pixmap->blit(*m_spinner_temp_FHD, eRect(m_spinner_pos_FHD.topLeft(), eSize()), gRegion(m_spinner_pos_FHD), 0, 0, 0);

	}
	else
	{
		m_spinner_temp_HD->blit(*m_spinner_saved_HD, eRect(0, 0, 0, 0), eRect(ePoint(0, 0), m_spinner_pos_HD.size()), 0, 0, 0);

		if (m_spinner_pic[m_spinner_i])
			m_spinner_temp_HD->blit(*m_spinner_pic[m_spinner_i], eRect(0, 0, 0, 0), eRect(ePoint(0, 0), m_spinner_pos_HD.size()), 0, 0, gPixmap::blitAlphaBlend);

		m_pixmap->blit(*m_spinner_temp_HD, eRect(m_spinner_pos_HD.topLeft(), eSize()), gRegion(m_spinner_pos_HD), 0, 0, 0);

	}

	m_spinner_i++;
	m_spinner_i %= m_spinner_num;
}

void gDC::setSpinner(eRect pos, ePtr<gPixmap> *pic, int len)
{
	m_nativeSpinner = false;
	ASSERT(m_pixmap);
	ASSERT(m_pixmap->surface);
	m_spinner_saved_HD = new gPixmap(pos.size(), m_pixmap->surface->bpp);
	m_spinner_temp_HD = new gPixmap(pos.size(), m_pixmap->surface->bpp);
	m_spinner_saved_FHD = new gPixmap(pos.size(), m_pixmap->surface->bpp);
	m_spinner_temp_FHD = new gPixmap(pos.size(), m_pixmap->surface->bpp);
	m_spinner_pos_HD = pos;
	int x = (int)(float)pos.x() * 1.5;
	int y = (int)(float)pos.y() * 1.5;
	m_spinner_pos_FHD = eRect(ePoint(x, y), pos.size());

	m_spinner_i = 0;
	m_spinner_num = len;

	int i;
	if (m_spinner_pic)
		delete[] m_spinner_pic;

	m_spinner_pic = new ePtr<gPixmap>[len];

	for (i = 0; i < len; ++i)
		m_spinner_pic[i] = pic[i];
}

void gDC::setNativeSpinner(ePoint position, unsigned int color)
{
	m_nativeSpinnerPosition = ePoint(std::max(0, std::min(1280, position.x())), std::max(0, std::min(720, position.y())));
	setSpinnerColor(color);
	m_nativeSpinner = true;
	invalidateNativeSpinner();
}

void gDC::drawNativeSpinner()
{
	if (!m_pixmap || !m_pixmap->surface->data || islocked())
		return;
	const eSize screen = size();
	if (screen.width() < 8 || screen.height() < 8)
		return;
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	const uint64_t milliseconds = uint64_t(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
	if (screen != m_nativeSpinnerScreen)
	{
		// 32 / 48 / 64 pixels at HD / FHD / WQHD: equal apparent size on the TV.
		const int diameter = std::min(std::min(screen.width(), screen.height()), std::max(8, (32 * screen.height() + 360) / 720));
		const int x = std::max(0, std::min(screen.width() - diameter, m_nativeSpinnerPosition.x() * screen.width() / 1280));
		const int y = std::max(0, std::min(screen.height() - diameter, m_nativeSpinnerPosition.y() * screen.height() / 720));
		const eSize spinnerSize(diameter, diameter);
		m_nativeSpinnerRect = eRect(ePoint(x, y), spinnerSize);
		m_nativeSpinnerFrame = new gPixmap(spinnerSize, 32, gPixmap::accelNever);
		m_nativeSpinnerSaved = new gPixmap(spinnerSize, m_pixmap->surface->bpp, gPixmap::accelNever);
		m_nativeSpinnerTemp = new gPixmap(spinnerSize, m_pixmap->surface->bpp, gPixmap::accelNever);
		m_spinnerRenderer.resize(diameter);
		m_nativeSpinnerScreen = screen;
		m_nativeSpinnerVisible = false;
	}
	const eRect local(ePoint(0, 0), m_nativeSpinnerRect.size());
	if (!m_nativeSpinnerVisible)
	{
		m_nativeSpinnerSaved->blit(*m_pixmap, eRect(-m_nativeSpinnerRect.topLeft(), eSize()), gRegion(local), 0, 0, 0);
		m_nativeSpinnerStart = milliseconds;
		m_nativeSpinnerVisible = true;
	}
	m_spinnerRenderer.render(m_nativeSpinnerFrame->surface->data, m_nativeSpinnerFrame->surface->stride, milliseconds - m_nativeSpinnerStart, m_spinnerColor.load(std::memory_order_relaxed));
	m_nativeSpinnerTemp->blit(*m_nativeSpinnerSaved, eRect(), gRegion(local), 0, 0, 0);
	m_nativeSpinnerTemp->blit(*m_nativeSpinnerFrame, eRect(), gRegion(local), 0, 0, gPixmap::blitAlphaBlend);
	m_pixmap->blit(*m_nativeSpinnerTemp, eRect(m_nativeSpinnerRect.topLeft(), eSize()), gRegion(m_nativeSpinnerRect), 0, 0, 0);
}

DEFINE_REF(gDC);

eAutoInitPtr<gRC> init_grc(eAutoInitNumbers::graphic, "gRC");
