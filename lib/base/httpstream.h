#ifndef __lib_base_httpstream_h
#define __lib_base_httpstream_h

#include <lib/base/httpstreambase.h>

class eHttpStream: public eHttpStreamBase
{
	ssize_t readTransport(void *buf, size_t count, int initialtimeout, int interbytetimeout) override;
	ssize_t writeTransport(const void *buf, size_t count) override;

public:
	eHttpStream();
	~eHttpStream();
};

#endif
