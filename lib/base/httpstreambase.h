#ifndef __lib_base_httpstreambase_h
#define __lib_base_httpstreambase_h

#include <atomic>
#include <string>
#include <lib/base/ebase.h>
#include <lib/base/itssource.h>
#include <lib/base/thread.h>

/* HTTP protocol and reconnect handling shared by eHttpStream and eHttpsStream. */
class eHttpStreamBase: public iTsSource, public sigc::trackable, public eThread
{
	DECLARE_REF(eHttpStreamBase);

	const char *logName;
	const std::string scheme;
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
	time_t stableSince;

	int openUrl(const std::string &url, std::string &newurl);
	bool startReconnect();
	void thread();
	bool readPlaylist(long long contentLength, std::string &newurl);
	ssize_t readLine(char **buffer, size_t *bufsize);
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

protected:
	int streamSocket;

	eHttpStreamBase(const char *name, const char *urlScheme);

	/* The worker uses the virtual methods below, so each subclass must call this in its destructor. */
	void stopWorker();

	/* Called with a connected socket, returns 0 or a negative error (-ECONNRESET if temporary). */
	virtual int setupTransport(const std::string &hostname) { return 0; }
	virtual ssize_t readTransport(void *buf, size_t count, int initialtimeout, int interbytetimeout) = 0;
	virtual ssize_t writeTransport(const void *buf, size_t count) = 0;

public:
	virtual ~eHttpStreamBase();
	int open(const char *url);
	virtual int close();
};

#endif
