// SPDX-License-Identifier: MIT
#ifndef ICLOUDSTORE_H
#define ICLOUDSTORE_H

#include "IcloudClient.h"

#include <QSettings>
#include <bb/pim/notebook/NotebookEntry>
#include <bb/pim/notebook/NotebookService>

// Shows Apple reminders and notes in Remember: each reminder list in a folder
// "iCloud: <list>", notes in the folder "iCloud Notes". Only new notes
// added there reach Apple, nothing else done on the phone does.
class IcloudStore
{
public:
    explicit IcloudStore(bb::pim::notebook::NotebookService *service);

    // Call at the start of a sync, before anything is written to Remember: finds
    // the entries moved or deleted on the phone while their ids are still free.
    void checkPhone(QString *log);
    // Lets the next sync bring back the entries deleted on the phone. Returns how many.
    int restoreDeleted();
    void fillJob(IcJob *job, QString *log);
    // Writes the changes to Remember. Returns how many entries failed.
    int apply(const IcResult &result, QString *log);
    // Entries edited on the phone, which Apple does not get.
    int editedHere() const;

    QString folderName() const { return m_inbox.folderName(); }

private:
    bb::pim::notebook::NotebookEntry entryOf(const QString &key) const;
    bool isOurs(const bb::pim::notebook::NotebookEntry &entry, const QVariantMap &base) const;
    bb::pim::notebook::NotebookId folderFor(const QString &list, const QString &name, QString *log);
    bool write(const IcItem &item, const bb::pim::notebook::NotebookId &folder, QString *log);
    bool remove(const QString &key, QString *log);
    void noteCreated(const NewNoteResult &made, QString *log);
    bool wants(const QVariantMap &base, const SyncChoice &lists) const;
    void bringNotes(QString *log);
    void dropMark(const QString &key, bb::pim::notebook::NotebookEntry entry, QVariantMap base);
    void leaveOut(const QString &key, int *count, QString *log);
    void forget(const QString &key);
    bool followList(const IcItem &item, const bb::pim::notebook::NotebookId &folder, QString *log);
    void save(const QString &key, const bb::pim::notebook::NotebookEntry &entry, const QVariantMap &from);

    bb::pim::notebook::NotebookService *m_service;
    NoteInbox m_inbox;
    QSettings m_settings;
};

#endif
