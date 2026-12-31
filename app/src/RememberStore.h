// SPDX-License-Identifier: MIT
#ifndef REMEMBERSTORE_H
#define REMEMBERSTORE_H

#include "SyncChoice.h"
#include "TickTickParse.h"
#include "TickTickWrite.h"

#include <QList>
#include <QMultiHash>
#include <QSet>
#include <QSettings>
#include <QStringList>
#include <QVariantMap>
#include <bb/pim/notebook/NotebookEntry>
#include <bb/pim/notebook/NotebookService>

// The user-visible content of a Remember entry.
struct EntryData {
    QString title;
    QString text;
    QDateTime due;
    bool completed;
    EntryData() : completed(false) {}
};

// What a sync found on the phone side.
struct PhoneChanges {
    QList<TtChange> toSend; // edited or ticked off in Remember, unchanged in TickTick
    int kept;               // edits that cannot be sent back, kept on the phone
    int deleted;            // deleted in Remember, not to be deleted in TickTick
    int moved;
    PhoneChanges() : kept(0), deleted(0), moved(0) {}
};

// The entry's text with its line breaks, also if Remember stores it as HTML.
QString rememberPlainText(const bb::pim::notebook::NotebookEntry &entry);

// Writes TickTick data into the native Remember database and detects what was
// changed on the phone since SyncBerry last wrote an entry ("base/<task id>").
// Remember decides note vs task by the folder: task lists get their own
// folders; notes (NOTE lists and single notes in task lists) go into the
// built-in "Unfiled Entries - Notes" folder.
class RememberStore
{
public:
    explicit RememberStore(bb::pim::notebook::NotebookService *service);

    // Returns the folder for a TickTick list (created on first use), invalid id on error.
    bb::pim::notebook::NotebookId folderFor(const TtProject &project, QString *log);
    // The built-in notes folder, invalid id if there is none.
    bb::pim::notebook::NotebookId notesFolderId() const;
    // Call at the start of a sync. Remember can give the id of a deleted entry to
    // another one; a task whose id now belongs to a different entry is unlinked
    // from it, so that the other entry's content never gets into that task.
    void unlinkReused(QString *log);
    // Creates or updates the Remember entry of a TickTick task or note in the
    // given folder, moving it there if it is elsewhere. Entries changed only on
    // the phone are left alone and reported in *changes; if both sides changed,
    // TickTick wins and the phone's version is kept as a copy. False on error.
    bool upsert(const TtTask &task, const TtProject &project,
                const bb::pim::notebook::NotebookId &folder, PhoneChanges *changes, QString *log);
    // Deletes copies of the given list's notes that a failed move left behind.
    // Only entries that are not in use by SyncBerry and whose title and text are
    // exactly what SyncBerry wrote are deleted. Returns how many were deleted.
    int cleanLeftovers(const QList<TtTask> &tasks, const TtProject &project,
                       const bb::pim::notebook::NotebookId &taskFolder, QString *log);
    // Tasks of the given lists that TickTick no longer lists although their entry
    // is still open in Remember: "task id|project id". Tasks completed earlier
    // whose entry was deleted on the phone are added to *changes instead.
    // If goneLists is given, tasks of lists that are not in knownProjects are
    // returned too, and their list ids are added to it.
    QStringList missingTasks(const QSet<QString> &fetchedProjects, const QSet<QString> &seenTasks,
                             PhoneChanges *changes, const QSet<QString> &knownProjects = QSet<QString>(),
                             QSet<QString> *goneLists = 0);
    // Title and place of a task's entry, for the user.
    QString describe(const QString &taskId) const;
    QString titleOf(const QString &taskId) const;
    void completeEntry(const QString &taskId);
    // Deletes the entry of a task deleted in TickTick. An entry edited on the
    // phone meanwhile is kept, one with attachments is only marked completed.
    // True if the entry is gone.
    bool deleteEntry(const QString &taskId, QString *log);
    // Takes the entries of lists the user does not want off the phone. TickTick keeps
    // them, and so does the phone if they were changed here.
    void leaveOut(const SyncChoice &choice, QString *log);
    // False if Remember does not answer; its entries then only seem to be gone.
    bool isReachable() const;
    // What TickTick accepted in the write test, see ttWriteSelfTest().
    void setWritable(const QStringList &works) { m_writable = works; }
    // Adds the tasks written into the given list's Remember folder on the phone.
    // Call only once every list was synced: until then an entry the user moved
    // from another list would look new.
    void collectNew(const QString &projectId, const bb::pim::notebook::NotebookId &folder,
                    PhoneChanges *changes, QString *log) const;
    // Call right before sending. If the reply gets lost, the next sync links the
    // new TickTick task to the entry instead of creating either of them again.
    void aboutToCreate(const TtChange &change);
    void created(const TtChange &change, const QString &taskId, const QString &fingerprint);
    void createRejected(const TtChange &change);
    // Call after the change (or its edit part) reached TickTick.
    void editSent(const TtChange &change, const QString &fingerprint);
    void completionSent(const QString &taskId);
    void forget(const QString &taskId);
    // Lets the next sync recreate the entries deleted on the phone whose task is
    // still in TickTick. Returns how many.
    int restoreDeleted();
    // Removes the spike's "Remember Sync teszt" folder and its entries.
    void removeSpikeFolder(QString *log);
    int mappedCount() const;

private:
    bb::pim::notebook::Notebook notesFolder() const;
    bool isPlaced(const bb::pim::notebook::NotebookEntryId &id,
                  const bb::pim::notebook::NotebookId &folder, bool isNote) const;
    bool removeEntry(const bb::pim::notebook::NotebookEntryId &id, QString *log);
    QSet<QString> mappedEntryIds() const;
    QString entryBeingCreated(const TtTask &task) const;
    void link(const QString &taskId, const QString &entryId, const QString &projectId);
    void unlink(const QString &taskId, bool unsure);
    TtChange deletion(const QString &taskId, const QString &projectId, const QString &title) const;
    // An entry that could be the one looked for, moved to any folder and edited.
    bool hasLookalike(const QVariantMap &base) const;
    void saveCreated(const QString &taskId, const bb::pim::notebook::NotebookEntry &entry);
    QVariantMap base(const QString &taskId) const;
    void saveBase(const QString &taskId, const EntryData &phone, const QString &fingerprint);
    bb::pim::notebook::NotebookEntry findMoved(const QVariantMap &base);
    // Fills in what was edited; returns what cannot be sent back (empty if nothing).
    QStringList collectEdit(const EntryData &phone, const EntryData &last, const TtTask &task,
                            bool isNote, TtChange *change) const;
    bool saveCopy(const EntryData &phone, bool isNote, const bb::pim::notebook::NotebookId &folder, QString *log);
    bb::pim::notebook::NotebookService *m_service;
    QSettings m_settings;
    QStringList m_writable;
};

#endif
