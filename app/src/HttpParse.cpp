// SPDX-License-Identifier: MIT
#include "HttpParse.h"

#include <stdlib.h>
#include <string.h>

namespace {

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

} // namespace

bool httpHeaderInfo(const std::string &raw, size_t *hdrEnd, long long *bodyLen, bool *chunked, bool *keep)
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

bool httpResponseComplete(const std::string &raw)
{
    size_t hdrEnd = 0;
    long long bodyLen = -1;
    bool chunked = false;
    if (!httpHeaderInfo(raw, &hdrEnd, &bodyLen, &chunked, 0))
        return false;
    if (chunked)
        return raw.size() >= hdrEnd + 5 && raw.compare(raw.size() - 5, 5, "0\r\n\r\n") == 0
            && (raw.size() == hdrEnd + 5 || raw.compare(raw.size() - 7, 2, "\r\n") == 0);
    return bodyLen >= 0 && (long long)(raw.size() - hdrEnd) >= bodyLen;
}

bool httpParseResponse(const std::string &raw, TlsHttpResult *r)
{
    size_t hdrEnd = 0;
    long long bodyLen = -1;
    bool chunked = false;
    if (!httpHeaderInfo(raw, &hdrEnd, &bodyLen, &chunked, 0)) {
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
    r->head = head;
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
        if (eol == std::string::npos) { // the closing "0" chunk never came
            r->error = "truncated chunked answer";
            return false;
        }
        const unsigned long len = strtoul(body.c_str() + p, 0, 16);
        p = eol + 2;
        if (len == 0)
            break;
        if (len > body.size() - p) {
            r->error = "truncated chunked answer";
            return false;
        }
        out.append(body, p, len);
        p += len + 2;
    }
    r->body = out;
    return true;
}
