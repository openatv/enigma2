#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <time.h>

#include <algorithm>

#include <lib/base/httpstreambase.h>
#include <lib/base/eerror.h>
#include <lib/base/wrappers.h>
#include <lib/base/esettings.h>

DEFINE_REF(eHttpStreamBase);

/* Resolve a Location header against the url of the request (RFC 3986). */
static std::string resolveLocation(const std::string &url, std::string location)
{
	const size_t delimiter = location.find_first_of(":/?#");
	if (delimiter != std::string::npos && delimiter > 0 && location[delimiter] == ':')
		return location; // Already absolute.

	location = location.substr(0, location.find('#'));
	std::string base = url.substr(0, url.find('#'));
	if (location.empty())
		return base;
	const size_t authority = base.find("://") + 3; // openUrl() has checked the scheme.
	if (location.compare(0, 2, "//") == 0)
		return base.substr(0, authority - 2) + location;

	base = base.substr(0, base.find('?', authority));
	size_t path = base.find('/', authority);
	if (path == std::string::npos)
	{
		path = base.length();
		base += '/';
	}
	if (location[0] == '?')
		return base + location;

	std::string query;
	const size_t queryindex = location.find('?');
	if (queryindex != std::string::npos)
	{
		query = location.substr(queryindex);
		location.erase(queryindex);
	}
	if (location[0] != '/')
		location.insert(0, base.substr(path, base.rfind('/') + 1 - path));

	// Remove the "." and ".." segments.
	std::string result;
	for (size_t start = 0; start < location.length();)
	{
		const size_t next = std::min(location.find('/', start + 1), location.length());
		const std::string segment = location.substr(start, next - start);
		const bool parent = segment == "/..";
		if (parent && !result.empty())
			result.erase(result.rfind('/'));
		if (!parent && segment != "/.")
			result += segment;
		else if (next == location.length())
			result += '/';
		start = next;
	}
	return base.substr(0, path) + result + query;
}

eHttpStreamBase::eHttpStreamBase(const char *name, const char *urlScheme)
	: logName(name), scheme(urlScheme)
{
	streamSocket = -1;
	connectionStatus = FAILED;
	isChunked = false;
	currentChunkSize = 0;
	partialPktSz = 0;
	tmpBufSize = 32;
	tmpBuf = (char*)malloc(tmpBufSize);
	startDelay = 0;
	reconnecting = false;
	finiteBody = false;
	reconnectCount = 0;
	stableSince = -1;
	if (eSettings::remote_fallback_enabled)
		startDelay = 500000;
	else {
		int _startDelay = eSettings::http_startdelay;
		if (_startDelay > 0)
			startDelay = _startDelay * 1000;
	}
}

eHttpStreamBase::~eHttpStreamBase()
{
	free(tmpBuf);
}

void eHttpStreamBase::stopWorker()
{
	abort_badly();
	kill();
	close();
}

ssize_t eHttpStreamBase::readLine(char **buffer, size_t *bufsize)
{
	size_t i = 0;
	while (true)
	{
		if (i >= *bufsize)
		{
			char *newbuf = (char*)realloc(*buffer, (*bufsize) + 1024);
			if (newbuf == nullptr)
				return -ENOMEM;
			*buffer = newbuf;
			*bufsize = (*bufsize) + 1024;
		}
		ssize_t result = readTransport((*buffer) + i, 1, 3000, 100);
		if (result <= 0 || (*buffer)[i] == '\n')
		{
			(*buffer)[i] = '\0';
			return result <= 0 ? -1 : (ssize_t)i;
		}
		if ((*buffer)[i] != '\r') i++;
	}
}

/* Read a playlist until a stream url was found. Returns false if the body was cut off before that. */
bool eHttpStreamBase::readPlaylist(long long contentLength, std::string &newurl)
{
	std::string line;
	bool firstChunk = true;
	bool complete = false;
	while (true)
	{
		char c = '\n';
		if (isChunked && currentChunkSize == 0)
		{
			// A chunk ends with CR LF, this is not the end of a playlist line.
			if (!firstChunk && readLine(&tmpBuf, &tmpBufSize) != 0)
				return false;
			firstChunk = false;
			if (readLine(&tmpBuf, &tmpBufSize) <= 0)
				return false;
			char *end = tmpBuf;
			currentChunkSize = strtoul(tmpBuf, &end, 16);
			if (end == tmpBuf)
				return false;
			if (currentChunkSize == 0)
				finiteBody = complete = true; // The last chunk ends the body.
		}
		else if (!isChunked && contentLength == 0)
			complete = true;

		if (!complete)
		{
			if (readTransport(&c, 1, 3000, 100) > 0)
			{
				if (isChunked)
					--currentChunkSize;
				else if (contentLength > 0)
					--contentLength;
			}
			else if (isChunked || contentLength > 0)
				return false;
			else
				complete = true; // Without a length the end of the connection is the end of the body.
		}
		if (!complete && c != '\n')
		{
			if (c != '\r')
				line += c;
			continue;
		}
		// The last entry may end without a line break.
		if (!strncasecmp(line.c_str(), scheme.c_str(), scheme.length()))
		{
			newurl = line;
			eDebug("[%s] %s: playlist entry: %s", logName, __func__, newurl.c_str());
			return true;
		}
		if (complete)
			return true;
		line.clear();
	}
}

int eHttpStreamBase::openUrl(const std::string &url, std::string &newurl)
{
	int port;
	std::string hostname;
	std::string uri = url;
	std::string request;
	size_t buflen = 1024;
	char *linebuf = nullptr;
	int result;
	int failure = -1;
	char proto[100];
	int statuscode = 0;
	char statusmsg[100];
	bool playlist = false;
	bool contenttypeparsed = false;
	long long contentLength = -1;

	close();
	isChunked = false;
	currentChunkSize = 0;
	finiteBody = false;

	std::string user_agent = "HbbTV/1.1.1 (+PVR+RTSP+DL; Sonic; TV44; 1.32.455; 2.002) Bee/3.5";
	std::string extra_headers = "";
	size_t pos = uri.find('#');
	if (pos != std::string::npos)
	{
		extra_headers = uri.substr(pos + 1);
		uri = uri.substr(0, pos);

		pos = extra_headers.find("User-Agent=");
		if (pos != std::string::npos)
		{
			size_t hpos_start = pos + 11;
			size_t hpos_end = extra_headers.find('&', hpos_start);
			if (hpos_end != std::string::npos)
				user_agent = extra_headers.substr(hpos_start, hpos_end - hpos_start);
			else
				user_agent = extra_headers.substr(hpos_start);
		}
	}

	if (strncasecmp(uri.c_str(), scheme.c_str(), scheme.length()))
	{
		eDebug("[%s] %s: unsupported url: %s", logName, __func__, uri.c_str());
		return -1;
	}

	int pathindex = uri.find("/", scheme.length());
	if (pathindex > 0)
	{
		hostname = uri.substr(scheme.length(), pathindex - scheme.length());
		uri = uri.substr(pathindex, uri.length() - pathindex);
	}
	else
	{
		hostname = uri.substr(scheme.length());
		uri = "/";
	}
	int authenticationindex = hostname.find("@");
	if (authenticationindex > 0)
	{
		authorizationData = base64encode(hostname.substr(0, authenticationindex));
		hostname = hostname.substr(authenticationindex + 1);
	}
	int customportindex = hostname.find(":");
	if (customportindex > 0)
	{
		port = atoi(hostname.substr(customportindex + 1, hostname.length() - customportindex - 1).c_str());
		hostname = hostname.substr(0, customportindex);
	}
	else if (customportindex == 0)
	{
		port = atoi(hostname.substr(1, hostname.length() - 1).c_str());
		hostname = "localhost";
	}
	else
	{
		port = scheme == "https://" ? 443 : 80;
	}
	if (hostname.empty())
	{
		eDebug("[%s] %s: no host in url: %s", logName, __func__, url.c_str());
		return -1;
	}

	streamSocket = Connect(hostname.c_str(), port, 10);
	if (streamSocket < 0)
	{
		eDebug("[%s] Connect failed on %s", logName, hostname.c_str());
		failure = -EAGAIN; // The network (including DNS) may not be ready at boot.
		goto error;
	}

	result = setupTransport(hostname);
	if (result < 0)
	{
		failure = result;
		goto error;
	}

	request = "GET ";
	request.append(uri).append(" HTTP/1.1\r\n");
	request.append("Host: ").append(hostname).append("\r\n");
	request.append("User-Agent: ").append(user_agent).append("\r\n");
	if (authorizationData != "")
	{
		request.append("Authorization: Basic ").append(authorizationData).append("\r\n");
	}

	pos = 0;
	while (pos != std::string::npos && !extra_headers.empty())
	{
		std::string name, value;
		size_t start = pos;
		size_t len = std::string::npos;
		pos = extra_headers.find('=', pos);
		if (pos != std::string::npos)
		{
			len = pos - start;
			pos++;
			name = extra_headers.substr(start, len);
			start = pos;
			len = std::string::npos;
			pos = extra_headers.find('&', pos);
			if (pos != std::string::npos)
			{
				len = pos - start;
				pos++;
			}
			value = extra_headers.substr(start, len);
		}
		if (!name.empty() && !value.empty())
		{
			if (name.compare("User-Agent") == 0)
				continue;
			eDebug("[%s] setting extra-header '%s:%s'", logName, name.c_str(), value.c_str());
			request.append(name).append(": ").append(value).append("\r\n");
		}
		else
		{
			eDebug("[%s] Invalid header format %s", logName, extra_headers.c_str());
			break;
		}
	}

	request.append("Accept: */*\r\n");
	request.append("Connection: close\r\n");
	request.append("\r\n");

	writeTransport(request.c_str(), request.length());

	linebuf = (char*)malloc(buflen);

	result = readLine(&linebuf, &buflen);
	if (result <= 0)
	{
		failure = -ECONNRESET; // Temporary, the server may still be starting.
		goto error;
	}

	result = sscanf(linebuf, "%99s %d %99s", proto, &statuscode, statusmsg);
	if (statuscode != 301)
		if (result != 3 || (statuscode != 200 && statuscode != 206 && statuscode != 302))
		{
			eDebug("[%s] %s: wrong http response code: %d", logName, __func__, statuscode);
			if (statuscode >= 500)
				failure = -ECONNRESET; // Temporary, unlike 401/404.
			goto error;
		}
	if (statuscode == 206)
		finiteBody = true; // A range is never a live stream.

	while (true)
	{
		result = readLine(&linebuf, &buflen);
		if (result < 0)
		{
			// A cut off line is unusable.
			if (reconnecting)
			{
				failure = -ECONNRESET; // Temporary, the headers were cut off.
				goto error;
			}
			finiteBody = false; // Not a real end, let read() reconnect.
			break;
		}
		if (!contenttypeparsed)
		{
			char contenttype[33];
			if (sscanf(linebuf, "Content-Type: %32s", contenttype) == 1)
			{
				contenttypeparsed = true;
				if (!strcasecmp(contenttype, "application/text")
				|| !strcasecmp(contenttype, "audio/x-mpegurl")
				|| !strcasecmp(contenttype, "audio/mpegurl")
				|| !strcasecmp(contenttype, "application/m3u"))
				{
					/* assume we'll get a playlist, some text file containing a stream url */
					playlist = true;
				}
				continue;
			}
		}
		if (((statuscode == 301) || (statuscode == 302) || (statuscode == 303) || (statuscode == 307) || (statuscode == 308)) &&
				strncasecmp(linebuf, "location:", 9) == 0)
		{
			const char *location = &linebuf[9];
			while (*location == ' ' || *location == '\t')
				++location;
			newurl = resolveLocation(url, location);
			if (!extra_headers.empty())
				newurl.append("#").append(extra_headers);
			eDebug("[%s] %s: redirecting to: %s", logName, __func__, newurl.c_str());
			break;
		}

		if (((statuscode == 200) || (statuscode == 206)) && !strncasecmp(linebuf, "transfer-encoding: chunked", strlen("transfer-encoding: chunked")))
		{
			isChunked = true;
		}
		if (statuscode == 200 && !strncasecmp(linebuf, "content-length:", 15))
		{
			finiteBody = true; // A known length means a file, its end is real.
			contentLength = strtoll(&linebuf[15], nullptr, 10);
		}
		if (result == 0)
		{
			// The headers are complete, the playlist entries follow.
			if (playlist)
			{
				const bool complete = readPlaylist(contentLength, newurl);
				if (newurl.empty() && reconnecting)
				{
					failure = -ECONNRESET; // Temporary, there is no stream url yet.
					goto error;
				}
				if (!complete)
					finiteBody = false; // Not a real end, let read() reconnect.
			}
			break;
		}
	}

	free(linebuf);
	return 0;
error:
	eDebug("[%s] %s failed", logName, __func__);
	free(linebuf);
	close();
	return failure;
}

int eHttpStreamBase::open(const char *url)
{
	streamUrl = url;
	stableSince = -1;
	/*
	 * We're in gui thread context here, and establishing
	 * a connection might block for up to 10 seconds.
	 * Spawn a new thread to establish the connection.
	 */
	connectionStatus = BUSY;
	eDebug("[%s] Start thread", logName);
	run();
	return 0;
}

void eHttpStreamBase::thread()
{
	hasStarted();
	if (reconnecting)
	{
		// Give the server a moment, the pause grows with each reconnect.
		struct timespec remaining = { (time_t)reconnectCount, 0 };
		// Destruction cancels this wait on zap/stop.
		while (nanosleep(&remaining, &remaining) < 0 && errno == EINTR)
			;
	}
	else
		usleep(startDelay); // wait up to half a second
	std::string currenturl, newurl;
	currenturl = streamUrl;
	unsigned int retries = 0;
	ConnectionStatus status = FAILED;
	for (unsigned int redirects = 0; redirects < 5;)
	{
		int result = openUrl(currenturl, newurl);
		if (result < 0)
		{
			// A redirect target may have expired, ask the original URL for a new one.
			const bool retryRedirect = reconnecting && redirects && result == -EAGAIN;
			if (result == -EAGAIN && !retryRedirect && retries < 4)
			{
				// Retry only connection failures, not HTTP errors such as 401/404 or TLS errors.
				// Stay BUSY so the existing stream can receive data when WiFi is ready.
				unsigned int delay = 2U << retries++;
				eDebug("[%s] Connection not ready, retry %u/4 in %u seconds", logName, retries, delay);
				struct timespec remaining = { (time_t)delay, 0 };
				// Runs only in this worker; destruction cancels this wait on zap/stop.
				while (nanosleep(&remaining, &remaining) < 0 && errno == EINTR)
					;
				continue;
			}
			if ((result == -ECONNRESET || retryRedirect) && reconnecting && reconnectCount < 5)
			{
				// The push thread leaves the counter alone while we are BUSY.
				++reconnectCount;
				eDebug("[%s] Reconnect failed, reconnect %u/5", logName, reconnectCount);
				struct timespec remaining = { (time_t)reconnectCount, 0 };
				// Destruction cancels this wait on zap/stop.
				while (nanosleep(&remaining, &remaining) < 0 && errno == EINTR)
					;
				currenturl = streamUrl;
				redirects = 0;
				continue;
			}
			/* connection failed */
			break;
		}
		if (newurl == "")
		{
			/* we have a valid stream connection */
			status = CONNECTED;
			break;
		}
		/* switch to new url */
		close();
		currenturl = newurl;
		newurl = "";
		++redirects;
	}
	eDebug("[%s] Thread end %s", logName, status == CONNECTED ? "connection" : "NO connection");
	connectionStatus = status;
	reconnecting = false;
}

/* Called from the push thread when a live stream drops: reopen it in the worker. */
bool eHttpStreamBase::startReconnect()
{
	if (finiteBody)
		return false; // The file ended normally, replaying it would loop forever.
	if (reconnectCount >= 5)
	{
		eDebug("[%s] Connection lost, giving up after %u reconnects", logName, reconnectCount);
		connectionStatus = FAILED; // Give up only once.
		return false;
	}
	// Join the previous worker: CONNECTED is published before it exits.
	kill();
	close();
	partialPktSz = 0;
	stableSince = -1;
	++reconnectCount;
	eDebug("[%s] Connection lost, reconnect %u/5", logName, reconnectCount);
	reconnecting = true;
	connectionStatus = BUSY;
	if (run() < 0)
	{
		reconnecting = false;
		connectionStatus = FAILED;
		errno = EIO;
		return false;
	}
	return true;
}

int eHttpStreamBase::close()
{
	int retval = -1;
	if (streamSocket >= 0)
	{
		retval = ::close(streamSocket);
		streamSocket = -1;
	}
	return retval;
}

ssize_t eHttpStreamBase::syncNextRead(void *buf, ssize_t length)
{
	const unsigned char *b = (const unsigned char*)buf;

	if (*b == 0x47)
	{
		// the current read is aligned
		// hold the last incomplete packet, even if it is all we have
		partialPktSz = length % packetSize;
	}
	else
	{
		// the current read is not aligned
		// get the head position of the last packet
		// so we'll try to align the next read
		const unsigned char *e = b + length - 1;
		while (e != b && *e != 0x47) e--;
		partialPktSz = (e != b) ? (b + length) - e : 0;
		if (partialPktSz >= packetSize)
			partialPktSz = 0; // not the head of an incomplete packet
	}

	// if the last packet is read partially save it to align the next read
	if (partialPktSz > 0)
		memcpy(partialPkt, b + length - partialPktSz, partialPktSz);
	return length - partialPktSz;
}

ssize_t eHttpStreamBase::httpChunkedRead(void *buf, size_t count)
{
	ssize_t ret = -1;
	size_t total_read = partialPktSz;
	const size_t held = partialPktSz;

	// write partial packet from the previous read
	if (partialPktSz > 0)
	{
		memcpy(buf, partialPkt, partialPktSz);
		partialPktSz = 0;
	}

	if (!isChunked)
	{
		ret = readTransport(((char*)buf) + total_read, count - total_read, 5000, 100);
		if (ret > 0)
		{
			ret += total_read;
			ret = syncNextRead(buf, ret);
		}
	}
	else
	{
		while (total_read < count)
		{
			if (0 == currentChunkSize)
			{
				ret = readLine(&tmpBuf, &tmpBufSize);
				// Skip the CR LF of the last chunk, but do not wait for the next one if we have new data.
				if (ret == 0 && total_read == held)
					ret = readLine(&tmpBuf, &tmpBufSize);
				if (ret <= 0 && total_read == held)
					return ret; // No new data, drop the held partial packet.
				if (ret <= 0)
					break;
				currentChunkSize = strtol(tmpBuf, nullptr, 16);
				if (currentChunkSize == 0)
				{
					finiteBody = true; // The last chunk ends the body.
					return -1;
				}
			}

			size_t to_read = count - total_read;
			if (currentChunkSize < to_read)
				to_read = currentChunkSize;

			// do not wait too long if we have new data in the buffer already
			ret = readTransport(((char*)buf) + total_read, to_read, ((total_read > held) ? 100 : 5000), 100);
			if (ret <= 0 && total_read == held)
				return ret; // No new data, drop the held partial packet.
			if (ret <= 0)
				break;
			currentChunkSize -= ret;
			total_read += ret;
		}
		if (total_read > 0)
		{
			ret = syncNextRead(buf, total_read);
		}
	}
	return ret;
}

ssize_t eHttpStreamBase::read(off_t offset, void *buf, size_t count)
{
	if (connectionStatus == BUSY)
	{
		usleep(100000); // Keep the push thread from spinning while the worker connects.
		errno = EAGAIN;
		return -1;
	}
	else if (connectionStatus == FAILED)
	{
		errno = EIO; // Do not reuse a previous EAGAIN in the reader thread.
		return -1;
	}
	errno = 0;
	ssize_t ret = httpChunkedRead(buf, count);
	if (ret > 0)
	{
		// Only time with stream data resets the reconnect budget.
		struct timespec now = {};
		if (clock_gettime(CLOCK_MONOTONIC, &now) == 0)
		{
			if (stableSince < 0)
				stableSince = now.tv_sec;
			else if (now.tv_sec - stableSince >= 60)
				reconnectCount = 0;
		}
	}
	if (ret == 0 && partialPktSz)
	{
		errno = EAGAIN; // Only a partial packet so far, wait for the rest.
		return -1;
	}
	// EINTR means stop/zap.
	if (ret <= 0 && errno != EINTR && startReconnect())
	{
		errno = EAGAIN;
		return -1;
	}
	return ret;
}

int eHttpStreamBase::valid()
{
	return connectionStatus == CONNECTED && streamSocket >= 0;
}

off_t eHttpStreamBase::length()
{
	return (off_t)-1;
}

off_t eHttpStreamBase::offset()
{
	return 0;
}

int eHttpStreamBase::reconnect()
{
	close();
	return open(streamUrl.c_str());
}
