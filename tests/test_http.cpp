// SPDX-License-Identifier: MIT
#include "HttpParse.h"
#include "SyncLock.h"
#include "check.h"

#include <string>
#include <sys/wait.h>
#include <unistd.h>

static const std::string kChunked = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n";

static bool parses(const std::string &raw, TlsHttpResult *r)
{
    *r = TlsHttpResult();
    return httpParseResponse(raw, r);
}

static void testParse()
{
    TlsHttpResult r;
    const std::string head = "HTTP/1.1 201 Created\r\nCONTENT-LENGTH: 5\r\n\r\n";
    CHECK(!httpResponseComplete("HTTP/1.1 201 Created\r\nContent-Le"));
    CHECK(!httpResponseComplete(head + "[1,2"));
    CHECK(httpResponseComplete(head + "[1,2]"));
    CHECK(parses(head + "[1,2]", &r) && r.status == 201 && r.body == "[1,2]");
    CHECK(!parses(head + "[1,2", &r) && !r.error.empty());

    const std::string chunks = kChunked + "4\r\n[1,2\r\nA;x=y\r\n,3,4,5,6,7\r\n1\r\n]\r\n0\r\n\r\n";
    CHECK(httpResponseComplete(chunks));
    CHECK(parses(chunks, &r) && r.body == "[1,2,3,4,5,6,7]");
    CHECK(parses(kChunked + "0\r\n\r\n", &r) && r.body.empty());
    // Cut off, also right between two chunks.
    CHECK(!parses(kChunked + "4\r\n[1,2\r\n", &r) && !r.error.empty());
    CHECK(!parses(kChunked + "FF\r\n[1,2\r\n", &r));
    CHECK(!parses(kChunked + "FFFFFFFFFFFFFFFF\r\n[1,2\r\n0\r\n\r\n", &r));
    CHECK(!parses(kChunked, &r));

    CHECK(httpResponseComplete("HTTP/1.1 204 No Content\r\nServer: x\r\n\r\n"));
    CHECK(parses("HTTP/1.1 429 Slow down\r\nRetry-After: 7\r\nContent-Length: 0\r\n\r\n", &r));
    CHECK(r.status == 429 && r.retryAfter == 7);
    CHECK(!parses("", &r));
    CHECK(!parses("SSH-2.0-OpenSSH_9.6\r\n\r\n", &r));

    size_t end = 0;
    long long length = 0;
    bool chunked = false, keep = false;
    CHECK(httpHeaderInfo(head, &end, &length, &chunked, &keep) && keep && length == 5 && end == head.size());
    CHECK(httpHeaderInfo("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: 1\r\n\r\n", &end, &length, &chunked, &keep) && !keep);
    CHECK(httpHeaderInfo("HTTP/1.1 200 OK\r\n\r\n", &end, &length, &chunked, &keep) && !keep && length < 0);
}

// The app and the background program are two processes.
static void testLock()
{
    char path[] = "/tmp/syncberry-lock-XXXXXX";
    close(mkstemp(path));
    unlink(path);
    int toChild[2], toParent[2];
    CHECK(pipe(toChild) == 0 && pipe(toParent) == 0);
    const pid_t child = fork();
    char c = 0;
    if (child == 0) {
        c = syncLockAcquire(path) ? 'y' : 'n';
        if (write(toParent[1], &c, 1) != 1 || read(toChild[0], &c, 1) != 1)
            _exit(1);
        _exit(0); // without releasing, like a program that was killed
    }
    CHECK(read(toParent[0], &c, 1) == 1 && c == 'y');
    CHECK(!syncLockAcquire(path));
    CHECK(!syncLockRefresh(path));
    syncLockRelease(path); // not ours: must stay
    CHECK(access(path, F_OK) == 0);
    CHECK(write(toChild[1], &c, 1) == 1);
    int status = 0;
    waitpid(child, &status, 0);
    CHECK(syncLockAcquire(path)); // its owner is gone
    CHECK(syncLockRefresh(path));
    syncLockRelease(path);
    CHECK(access(path, F_OK) != 0);
}

int main()
{
    testParse();
    testLock();
    return result("http");
}
