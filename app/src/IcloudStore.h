// SPDX-License-Identifier: MIT
#ifndef ICLOUDSTORE_H
#define ICLOUDSTORE_H

#include "IcloudClient.h"

#include <QSettings>
#include <bb/pim/notebook/NotebookEntry>
#include <bb/pim/notebook/NotebookService>

// Shows Apple reminders and notes in Remember: each reminder list in a folder
// "iCloud: <list>", notes in the built-in notes folder. One way: nothing done on
// the phone reaches Apple.
class IcloudStore
{
public:
    explicit IcloudStore(bb::pim::notebook::NotebookService *service) : m_service(service) {}

    // Call at the start of a sync, before anything is written to Remember: finds
    // the entries moved or deleted on the phone while their ids are still free.
    void checkPhone(QString *log);
    // Lets the next sync bring back the entries deleted on the phone. Returns how many.
    int restoreDeleted();
    void fillJob(IcJob *job) const;
    // Writes the changes to Remember. Returns how many entries failed.
    int apply(const IcResult &result, QString *log);
    // Entries edited on the phone, which Apple does not get.
    int editedHere() const;

private:
    bb::pim::notebook::NotebookEntry entryOf(const QString &key) const;
    bool isOurs(const bb::pim::notebook::NotebookEntry &entry, const QVariantMap &base) const;
    bb::pim::notebook::NotebookId folderFor(const QString &list, const QString &name, QString *log);
    bool write(const IcItem &item, const bb::pim::notebook::NotebookId &folder, QString *log);
    bool remove(const QString &key, QString *log);
    void forget(const QString &key);
    bool followList(const IcItem &item, const bb::pim::notebook::NotebookId &folder, QString *log);
    void save(const QString &key, const bb::pim::notebook::NotebookEntry &entry, const QVariantMap &from);

    bb::pim::notebook::NotebookService *m_service;
    QSettings m_settings;
};

#endif
