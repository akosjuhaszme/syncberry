// SPDX-License-Identifier: MIT
#include "TlsHttp.h"

#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>

namespace {

const int kConnectTimeout = 15000; // ms

std::string mbedErr(const char *what, int code)
{
    char buf[160];
    mbedtls_strerror(code, buf, sizeof buf);
    char out[256];
    snprintf(out, sizeof out, "%s: -0x%04X %s", what, (unsigned)(-code), buf);
    return out;
}

std::string verifyErr(unsigned flags)
{
    char buf[512];
    mbedtls_x509_crt_verify_info(buf, sizeof buf, "", flags);
    std::string s(buf);
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i] == '\n')
            s[i] = ';';
    return "certificate: " + s;
}

bool iequalsPrefix(const std::string &line, const char *prefix)
{
    const size_t n = strlen(prefix);
    if (line.size() < n)
        return false;
    for (size_t i = 0; i < n; ++i) {
        char a = line[i], b = prefix[i];
        if (a >= 'A' && a <= 'Z') a = char(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = char(b - 'A' + 'a');
        if (a != b)
            return false;
    }
    return true;
}

// Status and body framing from the header; false until it has arrived completely.
// bodyLen < 0 means that the header does not tell the length.
// *keep (may be 0) tells whether the server lets the connection be used again.
bool headerInfo(const std::string &raw, size_t *hdrEnd, long long *bodyLen, bool *chunked, bool *keep = 0)
{
    const size_t end = raw.find("\r\n\r\n");
    if (end == std::string::npos)
        return false;
    *hdrEnd = end + 4;
    *bodyLen = -1;
    *chunked = false;
    bool open = raw.compare(0, 8, "HTTP/1.1") == 0;
    size_t pos = raw.find("\r\n");
    while (pos < end) {
        const size_t next = raw.find("\r\n", pos + 2);
        const std::string line = raw.substr(pos + 2, next - pos - 2);
        if (iequalsPrefix(line, "content-length:"))
            *bodyLen = atoll(line.c_str() + 15);
        else if (iequalsPrefix(line, "transfer-encoding:") && line.find("chunked") != std::string::npos)
            *chunked = true;
        else if (iequalsPrefix(line, "connection:") && (line.find("close") != std::string::npos || line.find("Close") != std::string::npos))
            open = false;
        pos = next;
    }
    const size_t sp = raw.find(' ');
    if (sp < end && atoi(raw.c_str() + sp + 1) == 204)
        *bodyLen = 0;
    if (keep)
        *keep = open && (*chunked || *bodyLen >= 0);
    return true;
}

// True once raw holds the whole answer. Some servers keep the connection open
// despite "Connection: close", so waiting for its end would time out.
bool responseComplete(const std::string &raw)
{
    size_t hdrEnd = 0;
    long long bodyLen = -1;
    bool chunked = false;
    if (!headerInfo(raw, &hdrEnd, &bodyLen, &chunked))
        return false;
    if (chunked)
        return raw.size() >= hdrEnd + 5 && raw.compare(raw.size() - 5, 5, "0\r\n\r\n") == 0
            && (raw.size() == hdrEnd + 5 || raw.compare(raw.size() - 7, 2, "\r\n") == 0);
    return bodyLen >= 0 && (long long)(raw.size() - hdrEnd) >= bodyLen;
}

// Splits raw response into status + body; decodes chunked transfer encoding.
bool parseResponse(const std::string &raw, TlsHttpResult *r)
{
    size_t hdrEnd = 0;
    long long bodyLen = -1;
    bool chunked = false;
    if (!headerInfo(raw, &hdrEnd, &bodyLen, &chunked)) {
        r->error = "incomplete HTTP answer";
        return false;
    }
    const std::string head = raw.substr(0, hdrEnd - 4);
    std::string body = raw.substr(hdrEnd);
    const size_t sp = head.find(' ');
    if (head.compare(0, 5, "HTTP/") != 0 || sp == std::string::npos) {
        r->error = "not an HTTP answer";
        return false;
    }
    r->status = atoi(head.c_str() + sp + 1);
    for (size_t pos = head.find("\r\n"); pos != std::string::npos; pos = head.find("\r\n", pos + 2))
        if (iequalsPrefix(head.substr(pos + 2, 12), "retry-after:"))
            r->retryAfter = atoi(head.c_str() + pos + 14);

    if (!chunked) {
        if (bodyLen >= 0 && (long long)body.size() < bodyLen) {
            r->error = "truncated answer";
            return false;
        }
        r->body = body;
        return true;
    }
    std::string out;
    size_t p = 0;
    for (;;) {
        const size_t eol = body.find("\r\n", p);
        if (eol == std::string::npos)
            break;
        const unsigned long len = strtoul(body.c_str() + p, 0, 16);
        p = eol + 2;
        if (len == 0)
            break;
        if (p + len > body.size()) {
            r->error = "truncated chunked answer";
            return false;
        }
        out.append(body, p, len);
        p += len + 2;
    }
    r->body = out;
    return true;
}

// mbedtls_net_connect() waits as long as the system likes, which can be minutes
// while the phone has no proper network.
int connectWithin(mbedtls_net_context *net, const char *host, const char *port, int timeoutMs)
{
    signal(SIGPIPE, SIG_IGN); // as mbedtls_net_connect() does
    struct addrinfo hints, *list = 0;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    if (getaddrinfo(host, port, &hints, &list) != 0)
        return MBEDTLS_ERR_NET_UNKNOWN_HOST;
    int ret = MBEDTLS_ERR_NET_UNKNOWN_HOST;
    for (struct addrinfo *a = list; a; a = a->ai_next) {
        net->fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (net->fd < 0) {
            ret = MBEDTLS_ERR_NET_SOCKET_FAILED;
            continue;
        }
        ret = MBEDTLS_ERR_NET_CONNECT_FAILED;
        if (mbedtls_net_set_nonblock(net) == 0) {
            bool connected = connect(net->fd, a->ai_addr, a->ai_addrlen) == 0;
            if (!connected && errno == EINPROGRESS) {
                int error = 0;
                socklen_t size = sizeof error;
                const int ready = mbedtls_net_poll(net, MBEDTLS_NET_POLL_WRITE, uint32_t(timeoutMs));
                if (ready == 0)
                    ret = MBEDTLS_ERR_SSL_TIMEOUT;
                connected = ready > 0 && getsockopt(net->fd, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && error == 0;
            }
            if (connected && mbedtls_net_set_block(net) == 0) {
                ret = 0;
                break;
            }
        }
        close(net->fd);
        net->fd = -1;
        if (ret == MBEDTLS_ERR_SSL_TIMEOUT)
            break; // the other addresses would take as long again
    }
    freeaddrinfo(list);
    return ret;
}

struct Connection {
    std::string host; // as given by the caller, with the port
    mbedtls_net_context net;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt ca;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;

    Connection()
    {
        mbedtls_net_init(&net);
        mbedtls_ssl_init(&ssl);
        mbedtls_ssl_config_init(&conf);
        mbedtls_x509_crt_init(&ca);
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&drbg);
    }
    ~Connection()
    {
        mbedtls_net_free(&net);
        mbedtls_ssl_free(&ssl);
        mbedtls_ssl_config_free(&conf);
        mbedtls_x509_crt_free(&ca);
        mbedtls_ctr_drbg_free(&drbg);
        mbedtls_entropy_free(&entropy);
    }
    std::string open(const std::string &hostPort, const std::string &caFile, int timeoutMs);
    // False if the server has closed the connection or sent something unasked.
    bool isIdle()
    {
        return mbedtls_ssl_get_bytes_avail(&ssl) == 0 && mbedtls_net_poll(&net, MBEDTLS_NET_POLL_READ, 0) == 0;
    }

private:
    Connection(const Connection &);
    Connection &operator=(const Connection &);
};

// A pointer, because the BB10 linker cannot handle static objects with destructors.
Connection *g_open = 0;

// Returns the error, empty on success.
std::string Connection::open(const std::string &hostPort, const std::string &caFile, int timeoutMs)
{
    host = hostPort;
    std::string name = host, port = "443";
    const size_t colon = host.find(':');
    if (colon != std::string::npos) {
        name = host.substr(0, colon);
        port = host.substr(colon + 1);
    }
    const char *pers = "syncberry";
    int ret = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy,
                                    (const unsigned char *)pers, strlen(pers));
    if (ret != 0)
        return mbedErr("rng", ret);
    ret = mbedtls_x509_crt_parse_file(&ca, caFile.c_str());
    if (ret < 0)
        return mbedErr("CA file", ret);
    ret = connectWithin(&net, name.c_str(), port.c_str(), timeoutMs < kConnectTimeout ? timeoutMs : kConnectTimeout);
    if (ret != 0)
        return mbedErr("connect", ret);
    ret = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT,
                                      MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret != 0)
        return mbedErr("config", ret);
    mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&conf, &ca, 0);
    mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
    mbedtls_ssl_conf_read_timeout(&conf, (uint32_t)timeoutMs);
    ret = mbedtls_ssl_setup(&ssl, &conf);
    if (ret != 0)
        return mbedErr("setup", ret);
    ret = mbedtls_ssl_set_hostname(&ssl, name.c_str()); // SNI + name check
    if (ret != 0)
        return mbedErr("hostname", ret);
    mbedtls_ssl_set_bio(&ssl, &net, mbedtls_net_send, 0, mbedtls_net_recv_timeout);

    while ((ret = mbedtls_ssl_handshake(&ssl)) != 0) {
        if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE)
            break;
    }
    if (ret != 0) {
        const unsigned flags = mbedtls_ssl_get_verify_result(&ssl);
        return ret == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED && flags ? verifyErr(flags) : mbedErr("TLS handshake", ret);
    }
    return std::string();
}

// Sends one request and reads its answer into *raw. Returns the error, empty on success.
std::string exchange(Connection *c, const std::string &req, std::string *raw)
{
    int ret = 0;
    size_t sent = 0;
    while (sent < req.size()) {
        ret = mbedtls_ssl_write(&c->ssl, (const unsigned char *)req.data() + sent, req.size() - sent);
        if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE)
            continue;
        if (ret < 0)
            return mbedErr("send", ret);
        sent += size_t(ret);
    }
    unsigned char buf[4096];
    for (;;) {
        ret = mbedtls_ssl_read(&c->ssl, buf, sizeof buf);
        if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE)
            continue;
#if defined(MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET)
        if (ret == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET)
            continue;
#endif
        if (ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || ret == 0)
            return std::string();
        if (ret < 0) {
            // Some servers just drop the TCP connection after the body.
            return raw->empty() || ret != MBEDTLS_ERR_NET_CONN_RESET ? mbedErr("read", ret) : std::string();
        }
        raw->append((const char *)buf, size_t(ret));
        if (responseComplete(*raw))
            return std::string();
        if (raw->size() > 16u * 1024u * 1024u)
            return "answer too large";
    }
}

} // namespace

bool tlsHttpGlobalInit()
{
    return psa_crypto_init() == PSA_SUCCESS;
}

TlsHttpResult tlsHttpGet(const std::string &host, const std::string &path,
                         const std::vector<std::string> &headers,
                         const std::string &caFile, int timeoutMs)
{
    return tlsHttpRequest("GET", host, path, headers, std::string(), caFile, timeoutMs);
}

void tlsHttpClose()
{
    if (!g_open)
        return;
    mbedtls_ssl_close_notify(&g_open->ssl);
    delete g_open;
    g_open = 0;
}

TlsHttpResult tlsHttpRequest(const std::string &method, const std::string &host, const std::string &path,
                             const std::vector<std::string> &headers, const std::string &body,
                             const std::string &caFile, int timeoutMs)
{
    std::string req = method + " " + path + " HTTP/1.1\r\nHost: " + host + "\r\n";
    for (size_t i = 0; i < headers.size(); ++i)
        req += headers[i] + "\r\n";
    if (method != "GET") {
        char len[32];
        snprintf(len, sizeof len, "%lu", (unsigned long)body.size());
        if (!body.empty())
            req += "Content-Type: application/json\r\n";
        req += std::string("Content-Length: ") + len + "\r\n";
    }
    req += "\r\n";
    req += body;

    TlsHttpResult r;
    std::string raw;
    for (;;) {
        if (g_open && (g_open->host != host || !g_open->isIdle()))
            tlsHttpClose();
        const bool reused = g_open != 0;
        if (!reused) {
            g_open = new Connection;
            r.error = g_open->open(host, caFile, timeoutMs);
            if (!r.error.empty()) {
                tlsHttpClose();
                return r;
            }
        }
        r.tlsInfo = std::string(mbedtls_ssl_get_version(&g_open->ssl)) + " " + mbedtls_ssl_get_ciphersuite(&g_open->ssl);
        raw.clear();
        r.error = exchange(g_open, req, &raw);
        // The server may have closed the connection just as the request was sent.
        // Repeating anything but a GET could do the same thing twice.
        if (!reused || !raw.empty() || method != "GET")
            break;
        tlsHttpClose();
    }
    size_t hdrEnd = 0;
    long long bodyLen = -1;
    bool chunked = false, keep = false;
    if (!r.error.empty() || !responseComplete(raw) || !headerInfo(raw, &hdrEnd, &bodyLen, &chunked, &keep) || !keep
            || (!chunked && (long long)(raw.size() - hdrEnd) != bodyLen))
        tlsHttpClose();
    if (r.error.empty())
        parseResponse(raw, &r);
    return r;
}
