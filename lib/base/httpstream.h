#ifndef __lib_base_httpstream_h
#define __lib_base_httpstream_h

#include <atomic>
#include <string>
#include <lib/base/ebase.h>
#include <lib/base/itssource.h>
#include <lib/base/thread.h>

class eHttpStream: public iTsSource, public sigc::trackable, public eThread
{
	DECLARE_REF(eHttpStream);

	int streamSocket;
	enum ConnectionStatus { BUSY, CONNECTED, FAILED };
	std::atomic<ConnectionStatus> connectionStatus;
	bool isChunked;
	size_t currentChunkSize;
	std::string streamUrl;
	std::string authorizationData;
	char partialPkt[192];
	size_t partialPktSz;
	char* tmpBuf;
	size_t tmpBufSize;
	int startDelay;
	std::atomic<bool> reconnecting;
	bool finiteBody;
	unsigned int reconnectCount;
	time_t lastReconnect;

	int openUrl(const std::string &url, std::string &newurl);
	bool startReconnect();
	void thread();
	ssize_t httpChunkedRead(void *buf, size_t count);
	ssize_t syncNextRead(void *buf, ssize_t count);

	/* iTsSource */
	ssize_t read(off_t offset, void *buf, size_t count);
	off_t length();
	off_t offset();
	int valid();
	bool isStream() { return true; };
	bool isConnecting() { return connectionStatus == BUSY; }
	int reconnect();

public:
	eHttpStream();
	~eHttpStream();
	int open(const char *url);
	int close();
};

#endif
