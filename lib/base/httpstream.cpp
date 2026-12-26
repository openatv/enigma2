#include <cstdio>
#include <cerrno>
#include <time.h>

#include <lib/base/httpstream.h>
#include <lib/base/eerror.h>
#include <lib/base/wrappers.h>
#include <lib/base/esettings.h>

DEFINE_REF(eHttpStream);

eHttpStream::eHttpStream()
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

eHttpStream::~eHttpStream()
{
	abort_badly();
	kill();
	free(tmpBuf);
	close();
}

int eHttpStream::openUrl(const std::string &url, std::string &newurl)
{
	int port;
	std::string hostname;
	std::string uri = url;
	std::string request;
	size_t buflen = 1024;
	char *linebuf = NULL;
	int result;
	int failure = -1;
	char proto[100];
	int statuscode = 0;
	char statusmsg[100];
	bool playlist = false;
	bool contenttypeparsed = false;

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

	int pathindex = uri.find("/", 7);
	if (pathindex > 0)
	{
		hostname = uri.substr(7, pathindex - 7);
		uri = uri.substr(pathindex, uri.length() - pathindex);
	}
	else
	{
		hostname = uri.substr(7, uri.length() - 7);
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
		port = 80;
	}

	streamSocket = Connect(hostname.c_str(), port, 10);
	if (streamSocket < 0)
	{
		failure = -EAGAIN; // The network (including DNS) may not be ready at boot.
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
			eDebug("[eHttpStream] setting extra-header '%s:%s'", name.c_str(), value.c_str());
			request.append(name).append(": ").append(value).append("\r\n");
		}
		else
		{
			eDebug("[eHttpStream] Invalid header format %s", extra_headers.c_str());
			break;
		}
	}

	request.append("Accept: */*\r\n");
	request.append("Connection: close\r\n");
	request.append("\r\n");

	writeAll(streamSocket, request.c_str(), request.length());

	linebuf = (char*)malloc(buflen);

	result = readLine(streamSocket, &linebuf, &buflen);
	if (result <= 0)
	{
		failure = -ECONNRESET; // Temporary, the server may still be starting.
		goto error;
	}

	result = sscanf(linebuf, "%99s %d %99s", proto, &statuscode, statusmsg);
	if (statuscode != 301)
		if (result != 3 || (statuscode != 200 && statuscode != 206 && statuscode != 302))
		{
			eDebug("[eHttpStream] %s: wrong http response code: %d", __func__, statuscode);
			if (statuscode >= 500)
				failure = -ECONNRESET; // Temporary, unlike 401/404.
			goto error;
		}
	if (statuscode == 206)
		finiteBody = true; // A range is never a live stream.

	while (1)
	{
		result = readLine(streamSocket, &linebuf, &buflen);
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
		if (playlist && !strncasecmp(linebuf, "http://", 7))
		{
			newurl = linebuf;
			eDebug("[eHttpStream] %s: playlist entry: %s", __func__, newurl.c_str());
			break;
		}
		if (((statuscode == 301) || (statuscode == 302) || (statuscode == 303) || (statuscode == 307) || (statuscode == 308)) &&
				strncasecmp(linebuf, "location: ", 10) == 0)
		{
			newurl = &linebuf[10];
			if (!extra_headers.empty())
				newurl.append("#").append(extra_headers);
			eDebug("[eHttpStream] %s: redirecting to: %s", __func__, newurl.c_str());
			break;
		}

		if (((statuscode == 200) || (statuscode == 206)) && !strncasecmp(linebuf, "transfer-encoding: chunked", strlen("transfer-encoding: chunked")))
		{
			isChunked = true;
		}
		if (statuscode == 200 && !strncasecmp(linebuf, "content-length:", 15))
		{
			finiteBody = true; // A known length means a file, its end is real.
		}
		if (!playlist && result == 0)
			break;
		if (result < 0)
		{
			if (reconnecting && !playlist)
			{
				failure = -ECONNRESET; // The headers were cut off.
				goto error;
			}
			break;
		}
	}

	free(linebuf);
	return 0;
error:
	eDebug("[eHttpStream] %s failed", __func__);
	free(linebuf);
	close();
	return failure;
}

int eHttpStream::open(const char *url)
{
	streamUrl = url;
	stableSince = -1;
	/*
	 * We're in gui thread context here, and establishing
	 * a connection might block for up to 10 seconds.
	 * Spawn a new thread to establish the connection.
	 */
	connectionStatus = BUSY;
	eDebug("[eHttpStream] Start thread");
	run();
	return 0;
}

void eHttpStream::thread()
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
			if (result == -EAGAIN && retries < 4)
			{
				// Retry only connection failures, not HTTP errors such as 401/404.
				// Stay BUSY so the existing stream can receive data when WiFi is ready.
				unsigned int delay = 2U << retries++;
				eDebug("[eHttpStream] Connection not ready, retry %u/4 in %u seconds", retries, delay);
				struct timespec remaining = { (time_t)delay, 0 };
				// Runs only in this worker; destruction cancels this wait on zap/stop.
				while (nanosleep(&remaining, &remaining) < 0 && errno == EINTR)
					;
				continue;
			}
			if (result == -ECONNRESET && reconnecting && reconnectCount < 5)
			{
				// The push thread leaves the counter alone while we are BUSY.
				++reconnectCount;
				eDebug("[eHttpStream] Reconnect failed, reconnect %u/5", reconnectCount);
				struct timespec remaining = { (time_t)reconnectCount, 0 };
				// Destruction cancels this wait on zap/stop.
				while (nanosleep(&remaining, &remaining) < 0 && errno == EINTR)
					;
				currenturl = streamUrl; // A redirect target may have expired.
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
	eDebug("[eHttpStream] Thread end %s", status == CONNECTED ? "connection" : "NO connection");
	connectionStatus = status;
	reconnecting = false;
}

/* Called from the push thread when a live stream drops: reopen it in the worker. */
bool eHttpStream::startReconnect()
{
	if (finiteBody)
		return false; // The file ended normally, replaying it would loop forever.
	if (reconnectCount >= 5)
	{
		eDebug("[eHttpStream] Connection lost, giving up after %u reconnects", reconnectCount);
		connectionStatus = FAILED; // Give up only once.
		return false;
	}
	// Join the previous worker: CONNECTED is published before it exits.
	kill();
	close();
	partialPktSz = 0;
	stableSince = -1;
	++reconnectCount;
	eDebug("[eHttpStream] Connection lost, reconnect %u/5", reconnectCount);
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

int eHttpStream::close()
{
	int retval = -1;
	if (streamSocket >= 0)
	{
		retval = ::close(streamSocket);
		streamSocket = -1;
	}
	return retval;
}

ssize_t eHttpStream::syncNextRead(void *buf, ssize_t length)
{
	unsigned char *b = (unsigned char*)buf;
	unsigned char *e = b + length;
	partialPktSz = 0;

	if (*(char*)buf != 0x47)
	{
		// the current read is not aligned
		// get the head position of the last packet
		// so we'll try to align the next read
		while (e != b && *e != 0x47) e--;
	}
	else
	{
		// the current read is aligned
		// get the last incomplete packet position
		e -= length % packetSize;
	}

	if (e != b && e != (b + length))
	{
		partialPktSz = (b + length) - e;
		// if the last packet is read partially save it to align the next read
		if (partialPktSz > 0 && partialPktSz < packetSize)
		{
			memcpy(partialPkt, e, partialPktSz);
		}
	}
	return (length - partialPktSz);
}

ssize_t eHttpStream::httpChunkedRead(void *buf, size_t count)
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
		ret = timedRead(streamSocket,((char*)buf) + total_read , count - total_read, 5000, 100);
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
				ret = readLine(streamSocket, &tmpBuf, &tmpBufSize);
				// Skip the CR LF of the last chunk, but do not wait for the next one if we have new data.
				if (ret == 0 && total_read == held)
					ret = readLine(streamSocket, &tmpBuf, &tmpBufSize);
				if (ret < 0 && total_read == held)
					return -1;
				if (ret <= 0)
					break;
				currentChunkSize = strtol(tmpBuf, NULL, 16);
				if (currentChunkSize == 0)
				{
					finiteBody = true; // The last chunk ends the body.
					return -1;
				}
			}

			size_t to_read = count - total_read;
			if (currentChunkSize < to_read)
				to_read = currentChunkSize;

			// do not wait too long if we have something in the buffer already
			ret = timedRead(streamSocket, ((char*)buf) + total_read, to_read, ((total_read)? 100 : 5000), 100);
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

ssize_t eHttpStream::read(off_t offset, void *buf, size_t count)
{
	if (connectionStatus == BUSY)
	{
		if (!reconnecting)
			return 0;
		usleep(100000); // Keep the push thread from spinning while the worker reconnects.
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
	// A held partial packet is no loss, EINTR means stop/zap.
	if ((ret < 0 || (ret == 0 && !partialPktSz)) && errno != EINTR && startReconnect())
	{
		errno = EAGAIN;
		return -1;
	}
	return ret;
}

int eHttpStream::valid()
{
	return connectionStatus == CONNECTED && streamSocket >= 0;
}

off_t eHttpStream::length()
{
	return (off_t)-1;
}

off_t eHttpStream::offset()
{
	return 0;
}

int eHttpStream::reconnect()
{
	close();
	return open(streamUrl.c_str());
}
