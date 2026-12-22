#include <lib/gdi/egl/gl_errors.h>

#include <atomic>
#include <sys/eventfd.h>
#include <unistd.h>
#include <lib/base/ebase.h>
#include <lib/base/eerror.h>

namespace
{
// Recording neither allocates nor locks: it runs on the render thread.
struct ErrorSlot {
	std::atomic<const char*> stage{nullptr};
	std::atomic<GLenum> error{GL_NO_ERROR};
	std::atomic<unsigned int> count{0};
};

// One per stage and error code, far more than there are; never released.
ErrorSlot s_slots[1024];
std::atomic<unsigned int> s_unrecorded{0};
std::atomic<bool> s_report_pending{false};

// Without a current context some drivers report an error on every call.
constexpr unsigned int kMaxDrain = 1000;

void record(const char* stage, GLenum error)
{
	for (ErrorSlot& slot : s_slots) {
		const char* slotStage = nullptr;
		if (!slot.stage.compare_exchange_strong(slotStage, stage) && slotStage != stage)
			continue;
		// Another thread can claim the slot for a different error of this stage.
		GLenum slotError = GL_NO_ERROR;
		if (!slot.error.compare_exchange_strong(slotError, error) && slotError != error)
			continue;
		slot.count.fetch_add(1);
		return;
	}
	s_unrecorded.fetch_add(1);
}

void logErrors()
{
	// Before reading the counts: a later error requests the next log.
	s_report_pending.exchange(false);
	for (ErrorSlot& slot : s_slots) {
		const char* stage = slot.stage.load();
		if (!stage)
			break;
		if (const unsigned int count = slot.count.exchange(0))
			eWarning("[gEGLDC] GL error stage=%s error=0x%x count=%u", stage, slot.error.load(), count);
	}
	if (const unsigned int count = s_unrecorded.exchange(0))
		eWarning("[gEGLDC] GL errors without a free slot count=%u", count);
}

// Logs once per second; the timer only runs after an error.
class ErrorReports : public sigc::trackable
{
	int m_fd;
	ePtr<eSocketNotifier> m_notifier;
	ePtr<eTimer> m_timer;

	void requested(int)
	{
		eventfd_t value;
		eventfd_read(m_fd, &value);
		if (!m_timer->isActive())
			m_timer->start(1000, true);
	}

public:
	explicit ErrorReports(int fd) : m_fd(fd), m_notifier(eSocketNotifier::create(eApp, fd, eSocketNotifier::Read)), m_timer(eTimer::create(eApp))
	{
		CONNECT(m_notifier->activated, ErrorReports::requested);
		m_timer->timeout.connect(sigc::ptr_fun(logErrors));
	}

	bool request() { return eventfd_write(m_fd, 1) == 0; }
};

std::atomic<ErrorReports*> s_reports{nullptr};
}

namespace gles
{
GLenum takeErrors(const char* stage)
{
	const GLenum first = glGetError();
	if (first == GL_NO_ERROR)
		return first;

	GLenum error = first;
	for (unsigned int i = 0; error != GL_NO_ERROR && i < kMaxDrain; ++i, error = glGetError())
		record(stage, error);

	ErrorReports* reports = s_reports.load();
	if (!reports)
		logErrors();
	else if (!s_report_pending.exchange(true) && !reports->request())
		s_report_pending.store(false); // the next error tries again
	return first;
}

void startErrorReports()
{
	if (!eApp || s_reports.load())
		return;
	const int fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
	if (fd < 0) {
		eWarning("[gEGLDC] no eventfd, GL errors are logged on the render thread: %m");
		return;
	}
	s_reports.store(new ErrorReports(fd));
}
}
