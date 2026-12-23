// SPDX-License-Identifier: MIT
// Writes phone-side changes back to TickTick (so far: completing a task).
// Everything here is synchronous and runs on a worker thread. The task is read
// right before and after each write, so a stale or failed write is noticed.
#ifndef TICKTICKWRITE_H
#define TICKTICKWRITE_H

#include "TickTickParse.h"

#include <QByteArray>
#include <QString>
#include <QStringList>

// Transport, replaced by a fake server in tests.
struct TtTransport {
    virtual ~TtTransport() {}
    // Returns the HTTP status, 0 if there was no response (*error says why).
    virtual int request(const char *method, const QString &path, const QByteArray &json,
                        QByteArray *reply, QString *error) = 0;
};

// A task ticked off on the phone.
struct TtCompletion {
    QString taskId;
    QString projectId;
    QString title;       // for the log
    QString expected;    // ttFingerprint() of the version the phone shows
};

// Completes the task if it is still open and unchanged. Returns an empty string
// on success, otherwise the reason for the log.
QString ttComplete(TtTransport *http, const TtCompletion &completion);

// Creates a throwaway task, completes it and deletes it again. True if TickTick
// behaved as expected; *log gets one line per step.
bool ttWriteSelfTest(TtTransport *http, QStringList *log);

#endif
