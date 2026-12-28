#include <lib/base/httpstream.h>
#include <lib/base/wrappers.h>

eHttpStream::eHttpStream()
	: eHttpStreamBase("eHttpStream", "http://")
{
}

eHttpStream::~eHttpStream()
{
	stopWorker();
}

ssize_t eHttpStream::readTransport(void *buf, size_t count, int initialtimeout, int interbytetimeout)
{
	return timedRead(streamSocket, buf, count, initialtimeout, interbytetimeout);
}

ssize_t eHttpStream::writeTransport(const void *buf, size_t count)
{
	return writeAll(streamSocket, buf, count);
}
