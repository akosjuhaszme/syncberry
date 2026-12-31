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

// Shows Notion pages in a folder of Remember and finds the
// ones edited on the phone.
class NotionStore
{
public:
    explicit NotionStore(bb::pim::notebook::NotebookService *service);

    // Call at the start of a sync, before anything is written to Remember: finds
    // the notes moved or deleted on the phone while their entry ids are still free.
    void checkPhone(QString *log);
    // Lets the next sync bring back the notes deleted on the phone. Returns how many.
    int restoreDeleted();
    void fillJob(NotionJob *job, QString *log);
    // Notes edited on the phone that Notion does not have yet.
    QList<NotionEdit> phoneEdits() const;
    // True if there is a note from Notion with this title.
    bool hasTitle(const QString &title) const;
    // Writes the changes to Remember. Returns how many notes failed.
    int apply(const NotionResult &result, QString *log);

    QString folderName() const { return m_inbox.folderName(); }

private:
    QString noteText(const QString &pageText) const;
    bool isOurs(const bb::pim::notebook::NotebookEntry &entry, const QVariantMap &base) const;
    void bringNotes(QString *log);
    void leaveOut(const QString &pageId, int *count, QString *log);
    void noteCreated(const NewNoteResult &made, QString *log);
    void noteSent(const NotionSent &sent, QString *log);
    bool write(const NotionPage &page, QString *log);
    bool remove(const QString &pageId, QString *log);
    void forget(const QString &pageId);
    void dropMark(const QString &pageId, bb::pim::notebook::NotebookEntry entry, const QVariantMap &base);
    void save(const QString &pageId, const bb::pim::notebook::NotebookEntry &entry, const QString &edited);

    bb::pim::notebook::NotebookService *m_service;
    NoteInbox m_inbox;
    QSettings m_settings;
};

#endif
