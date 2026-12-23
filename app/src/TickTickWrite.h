// SPDX-License-Identifier: MIT
// Writes phone-side changes back to TickTick (edits and completion).
// Everything here is synchronous and runs on a worker thread. The task is read
// right before and after each write, so a stale or failed write is noticed, and so
// is a field TickTick lost: its API does not document how it treats an update.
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

// What was changed on the phone in one entry.
struct TtChange {
    QString taskId;
    QString projectId;
    QString label;       // the task's title in TickTick, for the log
    QString expected;    // ttFingerprint() of the version the phone's change is based on
    bool setTitle, setText, setDue, setTags, complete;
    QString title;
    QString text;        // without the tag line
    QDateTime due;       // invalid = remove the due date
    QStringList tags;
    // The entry as it was when the change was collected.
    QString phoneTitle, phoneText;
    QDateTime phoneDue;
    TtChange() : setTitle(false), setText(false), setDue(false), setTags(false), complete(false) {}
    bool isEdit() const { return setTitle || setText || setDue || setTags; }
};

struct TtWriteResult {
    bool edited;         // the edit is in TickTick
    bool completed;
    bool damaged;        // a field SyncBerry did not mean to change is different: stop editing
    QString fingerprint; // of the edited task
    QString message;     // empty on success
    TtWriteResult() : edited(false), completed(false), damaged(false) {}
};

// Applies the change if the task is still open and unchanged in TickTick.
TtWriteResult ttWriteChange(TtTransport *http, const TtChange &change);

// Tries writing on throwaway tasks, which it deletes again. Returns what worked
// without losing anything: "complete", "edit", "tags", "cleardue", "checklist".
// *log gets one line per step.
QStringList ttWriteSelfTest(TtTransport *http, QStringList *log);

#endif
