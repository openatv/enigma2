#ifndef __lib_base_httpsstream_h
#define __lib_base_httpsstream_h

#include <lib/base/httpstreambase.h>

#include <openssl/ssl.h>
#include <openssl/err.h>

class eHttpsStream: public eHttpStreamBase
{
	/* OpenSSL More Info https://wiki.openssl.org/index.php/SSL/TLS_Client */
	SSL_CTX *ctx;
	SSL *ssl;
	SSL_CTX* initCTX();
	void showCerts(SSL *ssl);

	int setupTransport(const std::string &hostname) override;
	ssize_t readTransport(void *buf, size_t count, int initialtimeout, int interbytetimeout) override;
	ssize_t writeTransport(const void *buf, size_t count) override;

public:
	eHttpsStream();
	~eHttpsStream();
	int close() override;
};

#endif
