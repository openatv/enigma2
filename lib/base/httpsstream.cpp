#include <cstdio>
#include <cerrno>
#include <time.h>

#include <lib/base/httpsstream.h>
#include <lib/base/eerror.h>
#include <lib/base/wrappers.h>
#include <lib/base/esettings.h>

// for shutdown
#include <sys/socket.h>

DEFINE_REF(eHttpsStream);

eHttpsStream::eHttpsStream()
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

	ctx = NULL;
	ssl = NULL;
}

eHttpsStream::~eHttpsStream()
{
	abort_badly();
	kill();
	free(tmpBuf);
	close();
}

int eHttpsStream::openUrl(const std::string &url, std::string &newurl)
{
	int retval;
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
	std::string PREFERRED_CIPHERS = "HIGH:!aNULL:!MD5:!RC4";
	const char *errstr = NULL;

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

	int pathindex = uri.find("/", 8);
	if (pathindex > 0)
	{
		hostname = uri.substr(8, pathindex - 8);
		uri = uri.substr(pathindex, uri.length() - pathindex);
	}
	else
	{
		hostname = uri.substr(8, uri.length() - 8);
		uri = "/";
	}
	int authenticationindex = hostname.find("@");
	if (authenticationindex > 0)
	{
		authorizationData =  base64encode(hostname.substr(0, authenticationindex));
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

	ctx = initCTX();
	if (!ctx)
	{
		eDebug("[eHttpsStream] initCTX failed");
		goto error;
	}

	streamSocket = Connect(hostname.c_str(), port, 10);
	if (streamSocket < 0)
	{
		eDebug("[eHttpsStream] Connect failed on %s", hostname.c_str());
		failure = -EAGAIN; // The network (including DNS) may not be ready at boot.
		goto error;
	}

	ssl = SSL_new(ctx);		/* create new SSL connection state */
	if (!ssl)
	{
		eDebug("[eHttpsStream] SSL_new failed");
		goto error;
	}

	/* set preffered ciphers */
	if (!SSL_set_cipher_list(ssl, PREFERRED_CIPHERS.c_str()))
	{
		eDebug("[eHttpsStream] SSL_set_cipher_list failed");
		goto error;
	}

	/* initialize TLS SNI extension when enabled */
#ifdef SSL_CTRL_SET_TLSEXT_HOSTNAME
	if (!SSL_set_tlsext_host_name(ssl, hostname.c_str()))
	{
		eDebug("[eHttpsStream] SSL_set_tlsext_host_name failed");
		goto error;
	}
#endif

	/* attach the socket descriptor */
	if (!SSL_set_fd(ssl, streamSocket))
	{
		eDebug("[eHttpsStream] SSL_set_fd failed");
		goto error;
	}

	retval = SSL_connect(ssl); //NOSONAR
	if (retval <= 0)
	{
		errstr = ERR_reason_error_string(ERR_get_error());
		eDebug("[eHttpsStream] SSL handshake failed: %s", errstr != NULL ? errstr : "unknown SSL error");
		failure = -ECONNRESET; // Temporary, the server may still be starting.
		goto error;
	}

	/* TODO Enigma2 settings should allow self signed certificates or error ones */
	retval = SSL_get_verify_result(ssl);
	if (retval != X509_V_OK)
	{
		if (retval == X509_V_ERR_DEPTH_ZERO_SELF_SIGNED_CERT || retval == X509_V_ERR_SELF_SIGNED_CERT_IN_CHAIN)
		{
			eWarning("[eHttpsStream] Self Signed Certificate!");
		}
		else
		{
			eWarning("[eHttpsStream] Certificate verification Error %ld", SSL_get_verify_result(ssl));
		}
	}

	eDebug("[eHttpsStream] Connected with %s encryption", SSL_get_cipher(ssl));
	showCerts(ssl);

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
			eDebug("[eHttpsStream] setting extra-header '%s:%s'", name.c_str(), value.c_str());
			request.append(name).append(": ").append(value).append("\r\n");
		}
		else
		{
			eDebug("[eHttpsStream] Invalid header format %s", extra_headers.c_str());
			break;
		}
	}

	request.append("Accept: */*\r\n");
	request.append("Connection: close\r\n");
	request.append("\r\n");

	SSL_writeAll(ssl, request.c_str(), request.length());

	linebuf = (char*)malloc(buflen);

	result = SSL_readLine(ssl, &linebuf, &buflen);
	if (result <= 0)
	{
		failure = -ECONNRESET; // Temporary, the server may still be starting.
		goto error;
	}

	result = sscanf(linebuf, "%99s %d %99s", proto, &statuscode, statusmsg);
	if (result != 3 || (statuscode != 200 && statuscode != 206 && statuscode != 302))
	{
		eDebug("[eHttpsStream] %s: wrong http response code: %d", __func__, statuscode);
		if (statuscode >= 500)
			failure = -ECONNRESET; // Temporary, unlike 401/404.
		goto error;
	}
	if (statuscode == 206)
		finiteBody = true; // A range is never a live stream.

	while (1)
	{
		result = SSL_readLine(ssl, &linebuf, &buflen);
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
		if (playlist && !strncasecmp(linebuf, "https://", 8))
		{
			newurl = linebuf;
			eDebug("[eHttpsStream] %s: playlist entry: %s", __func__, newurl.c_str());
			break;
		}
		if (((statuscode == 301) || (statuscode == 302) || (statuscode == 303) || (statuscode == 307) || (statuscode == 308)) &&
				strncasecmp(linebuf, "location: ", 10) == 0)
		{
			newurl = &linebuf[10];
			if (!extra_headers.empty())
				newurl.append("#").append(extra_headers);
			eDebug("[eHttpsStream] %s: redirecting to: %s", __func__, newurl.c_str());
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
	eDebug("[eHttpsStream] %s failed", __func__);
	free(linebuf);
	close();
	return failure;
}

int eHttpsStream::open(const char *url)
{
	streamUrl = url;
	stableSince = -1;
	/*
	 * We're in gui thread context here, and establishing
	 * a connection might block for up to 10 seconds.
	 * Spawn a new thread to establish the connection.
	 */
	connectionStatus = BUSY;
	eDebug("[eHttpsStream] Start thread");
	run();
	return 0;
}

void eHttpsStream::thread()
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
				// Retry only connection failures, not HTTP or TLS errors.
				// Stay BUSY so the existing stream can receive data when WiFi is ready.
				unsigned int delay = 2U << retries++;
				eDebug("[eHttpsStream] Connection not ready, retry %u/4 in %u seconds", retries, delay);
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
				eDebug("[eHttpsStream] Reconnect failed, reconnect %u/5", reconnectCount);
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
	eDebug("[eHttpsStream] Thread end %s", status == CONNECTED ? "connection" : "NO connection");
	connectionStatus = status;
	reconnecting = false;
}

/* Called from the push thread when a live stream drops: reopen it in the worker. */
bool eHttpsStream::startReconnect()
{
	if (finiteBody)
		return false; // The file ended normally, replaying it would loop forever.
	if (reconnectCount >= 5)
	{
		eDebug("[eHttpsStream] Connection lost, giving up after %u reconnects", reconnectCount);
		connectionStatus = FAILED; // Give up only once.
		return false;
	}
	// Join the previous worker: CONNECTED is published before it exits.
	kill();
	close();
	partialPktSz = 0;
	stableSince = -1;
	++reconnectCount;
	eDebug("[eHttpsStream] Connection lost, reconnect %u/5", reconnectCount);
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

int eHttpsStream::close()
{
	int retval = -1;

	if (ssl)
	{
		if (!SSL_shutdown(ssl))	/* try to shutdown up to 2 times */
		{
			if (streamSocket >= 0)
			{
				/* send TCP FIN to force shutdown */
				shutdown(streamSocket, SHUT_WR);
			}
			SSL_shutdown(ssl);
		}
		SSL_free(ssl);			/* release connection state */
		ssl = NULL;
	}

	if (ctx)
	{
		SSL_CTX_free(ctx);		/* release context */
		ctx = NULL;
	}

	if (streamSocket >= 0)
	{
		retval = ::close(streamSocket);
		streamSocket = -1;
	}
	return retval;
}

ssize_t eHttpsStream::syncNextRead(void *buf, ssize_t length)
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

ssize_t eHttpsStream::httpChunkedRead(void *buf, size_t count)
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
		ret = SSL_singleRead(ssl,((char*)buf) + total_read , count - total_read);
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
				ret = SSL_readLine(ssl, &tmpBuf, &tmpBufSize);
				// Skip the CR LF of the last chunk, but do not wait for the next one if we have new data.
				if (ret == 0 && total_read == held)
					ret = SSL_readLine(ssl, &tmpBuf, &tmpBufSize);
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
			ret = SSL_singleRead(ssl, ((char*)buf) + total_read, to_read);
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

ssize_t eHttpsStream::read(off_t offset, void *buf, size_t count)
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

int eHttpsStream::valid()
{
	return connectionStatus == CONNECTED && streamSocket >= 0;
}

off_t eHttpsStream::length()
{
	return (off_t)-1;
}

off_t eHttpsStream::offset()
{
	return 0;
}

SSL_CTX* eHttpsStream::initCTX()
{
	const SSL_METHOD *method = TLS_method();
	if (!method)
	{
		eDebug("[eHttpsStream] Failed to create TLS method");
		return NULL;
	}

	SSL_CTX *newctx = SSL_CTX_new(method);
	if (!newctx)
	{
		eDebug("[eHttpsStream] Failed to create SSL context");
		return NULL;
	}

	SSL_CTX_set_min_proto_version(newctx, TLS1_2_VERSION);
	SSL_CTX_set_options(newctx, SSL_OP_NO_COMPRESSION);

	SSL_CTX_set_default_verify_paths(newctx);
	if (!SSL_CTX_load_verify_locations(newctx, nullptr, "/etc/ssl/certs"))
	{
		eDebug("[eHttpsStream] Warning: failed to load trust store from /etc/ssl/certs");
	}

	/* load client certificate and key if both files exist */
	if (FILE *fp = fopen("/etc/enigma2/certificate.pem", "r"))
	{
		fclose(fp);
		if (SSL_CTX_use_certificate_chain_file(newctx, "/etc/enigma2/certificate.pem") == 1)
		{
			if (SSL_CTX_use_PrivateKey_file(newctx, "/etc/enigma2/key.pem", SSL_FILETYPE_PEM) == 1)
			{
				if (SSL_CTX_check_private_key(newctx) == 1)
					eDebug("[eHttpsStream] Client certificate loaded");
				else
					eWarning("[eHttpsStream] Client certificate and private key do not match");
			}
			else
			{
				eWarning("[eHttpsStream] Failed to load client private key from /etc/enigma2/key.pem");
			}
		}
		else
		{
			eWarning("[eHttpsStream] Failed to load client certificate from /etc/enigma2/certificate.pem");
		}
	}

	return newctx;
}

void eHttpsStream::showCerts(SSL *ssl)
{
	X509 *cert;
	char *line;

	cert = SSL_get1_peer_certificate(ssl);	/* get the server's certificate */
	if (cert)
	{
		eDebug("[eHttpsStream] Show Server Sertificates");
		line = X509_NAME_oneline(X509_get_subject_name(cert), 0, 0);
		eDebug("[eHttpsStream] Subject: %s", line);
		free(line); /* free the malloc'ed string */
		line = X509_NAME_oneline(X509_get_issuer_name(cert), 0, 0);
		eDebug("[eHttpsStream] Issuer: %s", line);
		free(line); /* free the malloc'ed string */
		X509_free(cert); /* free the malloc'ed certificate copy */
	}
	else
	{
		eWarning("[eHttpsStream] No certificates!");
	}
}

ssize_t eHttpsStream::SSL_writeAll(SSL *ssl, const void *buf, size_t count)
{
	int retval;
	char *ptr = (char*)buf;
	size_t handledcount = 0;
	while (handledcount < count)
	{
		retval = SSL_write(ssl, &ptr[handledcount], count - handledcount);

		if (retval == 0) return -1;
		if (retval < 0)
		{
			if (errno == EINTR) continue;
			eDebug("[eHttpsStream] SSL_writeAll error: %m");
			return retval;
		}
		handledcount += retval;
	}
	return handledcount;
}

ssize_t eHttpsStream::SSL_singleRead(SSL *ssl, void *buf, size_t count)
{
	int retval;
	while (1)
	{
		retval = SSL_read(ssl, buf, count);
		if (retval < 0)
		{
			if (errno == EINTR) continue;
			eDebug("[eHttpsStream] singleRead error: %m");
		}
		return retval;
	}
}

ssize_t eHttpsStream::SSL_readLine(SSL *ssl, char** buffer, size_t* bufsize)
{
	size_t i = 0;
	int result;
	while (1)
	{
		if (i >= *bufsize)
		{
			char *newbuf = (char*)realloc(*buffer, (*bufsize)+1024);
			if (newbuf == NULL)
				return -ENOMEM;
			*buffer = newbuf;
			*bufsize = (*bufsize) + 1024;
		}
		result = SSL_singleRead(ssl, (*buffer) + i, 1);
		if (result <= 0 || (*buffer)[i] == '\n')
		{
			(*buffer)[i] = '\0';
			return result <= 0 ? -1 : i;
		}
		if ((*buffer)[i] != '\r') i++;
	}
}
