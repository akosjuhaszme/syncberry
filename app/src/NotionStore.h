// SPDX-License-Identifier: MIT
#ifndef NOTIONSTORE_H
#define NOTIONSTORE_H

#include "NotionFetch.h"

#include <QSet>
#include <QSettings>
#include <QString>
#include <QVariantMap>
#include <bb/pim/notebook/NotebookEntry>
#include <bb/pim/notebook/NotebookService>

// Shows Notion pages as notes in Remember's built-in notes folder. One-way:
// what is changed on the phone never reaches Notion.
class NotionStore
{
public:
    explicit NotionStore(bb::pim::notebook::NotebookService *service) : m_service(service) {}

    // Call at the start of a sync, before anything is written to Remember: finds
    // the notes moved or deleted on the phone while their entry ids are still free.
    void checkPhone(QString *log);
    // Lets the next sync bring back the notes deleted on the phone. Returns how many.
    int restoreDeleted();
    void fillJob(NotionJob *job) const;
    // Writes the changes to Remember. Returns how many notes failed.
    int apply(const NotionResult &result, QString *log);

private:
    bool isOurs(const bb::pim::notebook::NotebookEntry &entry, const QVariantMap &base) const;
    QSet<QString> linkedEntries() const;
    bool write(const NotionPage &page, QString *log);
    bool remove(const QString &pageId, QString *log);
    void forget(const QString &pageId);
    void save(const QString &pageId, const bb::pim::notebook::NotebookEntry &entry, const QString &edited);

    bb::pim::notebook::NotebookService *m_service;
    QSettings m_settings;
};

#endif
