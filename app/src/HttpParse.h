// SPDX-License-Identifier: MIT
// The HTTP/1.1 part of TlsHttp, without network code (host tests: tests/).
#ifndef HTTPPARSE_H
#define HTTPPARSE_H

#include "TlsHttp.h"

#include <stddef.h>
#include <string>

// Status and body framing from the header; false until it has arrived completely.
// bodyLen < 0 means that the header does not tell the length.
// *keep (may be 0) tells whether the server lets the connection be used again.
bool httpHeaderInfo(const std::string &raw, size_t *hdrEnd, long long *bodyLen, bool *chunked, bool *keep);

// True once raw holds the whole answer. Some servers keep the connection open
// despite "Connection: close", so waiting for its end would time out.
bool httpResponseComplete(const std::string &raw);

// Splits raw response into status + body; decodes chunked transfer encoding.
// False with r->error set when it is not HTTP or was cut off.
bool httpParseResponse(const std::string &raw, TlsHttpResult *r);

#endif
