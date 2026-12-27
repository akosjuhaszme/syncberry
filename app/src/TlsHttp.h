// SPDX-License-Identifier: MIT
// Minimal blocking HTTPS client over a bundled Mbed TLS (TLS 1.2 + 1.3).
// BB10's system OpenSSL/Qt 4 stack cannot handshake with many current servers,
// so apps call this instead of QNetworkAccessManager. Plain C++, no Qt, no exceptions.
#ifndef TLSHTTP_H
#define TLSHTTP_H

#include <string>
#include <vector>

struct TlsHttpResult {
    int status;            // HTTP status, 0 if no response
    std::string body;      // decoded body (chunked handled)
    std::string head;      // status line and header lines, separated by CRLF
    std::string error;     // empty on success
    int retryAfter;        // seconds from a Retry-After header, 0 if none
    std::string tlsInfo;   // e.g. "TLSv1.3 TLS1-3-AES-128-GCM-SHA256"
    TlsHttpResult() : status(0), retryAfter(0) {}
};

// Call once from the main thread before any request.
bool tlsHttpGlobalInit();

// One request at a time (Mbed TLS is built without threading support); they may
// come from different threads. The connection stays open for the next request to
// the same host until tlsHttpClose().
// headers: full lines without CRLF, e.g. "Authorization: Bearer x".
// host: "example.com" or "example.com:8443".
// A non-empty body is sent as application/json.
TlsHttpResult tlsHttpRequest(const std::string &method, const std::string &host, const std::string &path,
                             const std::vector<std::string> &headers, const std::string &body,
                             const std::string &caFile, int timeoutMs);
TlsHttpResult tlsHttpGet(const std::string &host, const std::string &path,
                         const std::vector<std::string> &headers,
                         const std::string &caFile, int timeoutMs);
void tlsHttpClose();

#endif
