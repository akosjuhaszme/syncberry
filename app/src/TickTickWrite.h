// SPDX-License-Identifier: MIT
// Writes phone-side changes back to TickTick. Everything here is synchronous and
// runs on a worker thread. Every write is read back and compared, because the
// TickTick API does not document what happens to fields a request leaves out.
#ifndef TICKTICKWRITE_H
#define TICKTICKWRITE_H

#include "TickTickParse.h"

#include <QByteArray>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVariantMap>

// Transport, replaced by a fake server in tests.
struct TtTransport {
    virtual ~TtTransport() {}
    // Returns the HTTP status, 0 if there was no response (*error says why).
    virtual int request(const char *method, const QString &path, const QByteArray &json,
                        QByteArray *reply, QString *error) = 0;
};

// One phone-side change. An empty taskId means a new task.
struct TtChange {
    QString entryId;     // the Remember entry it came from
    QString taskId;
    QString projectId;
    QString expected;    // ttFingerprint() the phone's version is based on
    bool setTitle, setText, setDue, setTags, complete;
    QString title;       // always filled, also used in the log
    QString text;        // without the tag line
    QDateTime due;       // invalid = no due date
    QStringList tags;
    // What the phone showed when the change was collected.
    QString phoneText;
    TtChange() : setTitle(false), setText(false), setDue(false), setTags(false), complete(false) {}
    bool isEmpty() const { return !taskId.isEmpty() && !setTitle && !setText && !setDue && !setTags && !complete; }
};

struct TtWriteResult {
    bool edited;         // title/text/due/tags (or the new task) are in TickTick
    bool completed;
    bool damaged;        // TickTick changed something SyncBerry did not send: stop writing
    TtTask task;         // the task as TickTick returned it last
    QString message;     // for the log, empty on success
    TtWriteResult() : edited(false), completed(false), damaged(false) {}
};

TtWriteResult ttWriteChange(TtTransport *http, const TtChange &change);

// Creates a throwaway task, edits, completes and deletes it. True if TickTick
// behaved as expected and nothing was lost; *log gets one line per step.
bool ttWriteSelfTest(TtTransport *http, QStringList *log);

#endif
