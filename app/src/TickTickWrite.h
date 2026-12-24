// SPDX-License-Identifier: MIT
// Writes phone-side changes back to TickTick (edits, completion, deletion, new tasks).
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

// What was changed on the phone in one entry, or a new entry written there.
struct TtChange {
    QString taskId;      // empty for a new task
    QString entryId;     // new task: the Remember entry
    bool older;          // new task: written before SyncBerry could send new tasks
    QString timeZone;    // new task: IANA name, empty if not known
    QString projectId;
    QString label;       // the task's title in TickTick, for the log
    QString expected;    // ttFingerprint() of the version the phone's change is based on
    bool setTitle, setText, setDue, setTags, complete;
    bool remove;         // delete the task; if expected is empty, only if it is completed
    bool ask;            // only send with the user's approval
    QString title;
    QString text;        // without the tag line
    QDateTime due;       // invalid = remove the due date
    QStringList tags;
    // The entry as it was when the change was collected.
    QString phoneTitle, phoneText;
    QDateTime phoneDue;
    TtChange() : older(false), setTitle(false), setText(false), setDue(false), setTags(false), complete(false),
                 remove(false), ask(false) {}
    bool isNew() const { return taskId.isEmpty(); }
    bool isEdit() const { return setTitle || setText || setDue || setTags; }
};

struct TtWriteResult {
    bool edited;         // the edit is in TickTick
    bool completed;
    bool removed;        // the task is no longer in TickTick
    QString createdId;   // id of the new task
    bool rejected;       // the new task certainly was not created, or the task to delete has changed
    bool damaged;        // a field SyncBerry did not mean to change is different: stop editing
    QString fingerprint; // of the edited or new task
    QString message;     // empty on success
    TtWriteResult() : edited(false), completed(false), removed(false), rejected(false), damaged(false) {}
};

// Creates the new task, or applies the change if the task is still open and
// unchanged in TickTick.
TtWriteResult ttWriteChange(TtTransport *http, const TtChange &change);

// What became of a task that TickTick no longer lists.
enum TtFate { TtFateUnknown, TtFateCompleted, TtFateDeleted };
// The API does not document how a deleted task reads, so the write test learns it:
// `learned` is its result. `fetchedProjects` are the lists the task is not in.
// `otherProjects` are lists that were not fetched (closed ones); a task found
// there was moved, not deleted. *detail is for the log.
TtFate ttTaskFate(TtTransport *http, const QString &projectId, const QString &taskId,
                  const QStringList &learned, const QStringList &fetchedProjects,
                  const QStringList &otherProjects, QString *detail);

// Tries writing on throwaway tasks, which it deletes again. Returns what worked
// without losing anything: "create", "complete", "edit", "tags", "cleardue", "checklist",
// "delete", and "gone:<how a deleted task reads>" if that is not obvious.
// *log gets one line per step.
QStringList ttWriteSelfTest(TtTransport *http, QStringList *log);

#endif
