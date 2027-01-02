#include <cerrno>
#include <cstdio>

#include <lib/base/httpsstream.h>
#include <lib/base/eerror.h>

// for shutdown
#include <sys/socket.h>

eHttpsStream::eHttpsStream()
	: eHttpStreamBase("eHttpsStream", "https://"), ctx(nullptr), ssl(nullptr)
{
}

eHttpsStream::~eHttpsStream()
{
	stopWorker();
}

int eHttpsStream::setupTransport(const std::string &hostname)
{
	ctx = initCTX();
	if (!ctx)
	{
		eDebug("[eHttpsStream] initCTX failed");
		return -1;
	}

	ssl = SSL_new(ctx);		/* create new SSL connection state */
	if (!ssl)
	{
		eDebug("[eHttpsStream] SSL_new failed");
		return -1;
	}

	/* set preffered ciphers */
	if (!SSL_set_cipher_list(ssl, "HIGH:!aNULL:!MD5:!RC4"))
	{
		eDebug("[eHttpsStream] SSL_set_cipher_list failed");
		return -1;
	}

	/* initialize TLS SNI extension when enabled */
#ifdef SSL_CTRL_SET_TLSEXT_HOSTNAME
	if (!SSL_set_tlsext_host_name(ssl, hostname.c_str()))
	{
		eDebug("[eHttpsStream] SSL_set_tlsext_host_name failed");
		return -1;
	}
#endif

	/* attach the socket descriptor */
	if (!SSL_set_fd(ssl, streamSocket))
	{
		eDebug("[eHttpsStream] SSL_set_fd failed");
		return -1;
	}

	int retval = SSL_connect(ssl); //NOSONAR
	if (retval <= 0)
	{
		const char *errstr = ERR_reason_error_string(ERR_get_error());
		eDebug("[eHttpsStream] SSL handshake failed: %s", errstr != NULL ? errstr : "unknown SSL error");
		return -ECONNRESET; // Temporary, the server may still be starting.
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
	return 0;
}

int eHttpsStream::close()
{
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

	return eHttpStreamBase::close();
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

ssize_t eHttpsStream::writeTransport(const void *buf, size_t count)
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
			eDebug("[eHttpsStream] write error: %m");
			return retval;
		}
		handledcount += retval;
	}
	return handledcount;
}

ssize_t eHttpsStream::readTransport(void *buf, size_t count, int, int)
{
	int retval;
	while (1)
	{
		retval = SSL_read(ssl, buf, count);
		if (retval < 0)
		{
			if (errno == EINTR) continue;
			eDebug("[eHttpsStream] read error: %m");
		}
		return retval;
	}
}
