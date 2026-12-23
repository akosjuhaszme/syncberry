// SPDX-License-Identifier: MIT
#ifndef REMEMBERSTORE_H
#define REMEMBERSTORE_H

#include "TickTickParse.h"

#include <QList>
#include <QMultiHash>
#include <QSet>
#include <QSettings>
#include <QStringList>
#include <bb/pim/notebook/NotebookService>

// Writes TickTick data into the native Remember database (one-way, SyncBerry v0.1).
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
    // Creates or updates the Remember entry of a TickTick task or note in the
    // given folder, moving it there if an earlier sync put it elsewhere (*moved
    // is then incremented; *added for a new entry). Returns false on error.
    bool upsert(const TtTask &task, const TtProject &project,
                const bb::pim::notebook::NotebookId &folder, int *added, int *moved, QString *log);
    // Deletes copies of the given list's notes that a failed move left behind.
    // Only entries that are not in use by SyncBerry and whose title and text are
    // exactly what SyncBerry wrote are deleted. Returns how many were deleted.
    int cleanLeftovers(const QList<TtTask> &tasks, const TtProject &project,
                       const bb::pim::notebook::NotebookId &taskFolder, QString *log);
    // Tasks of the given lists that are no longer returned by TickTick
    // (completed or deleted there) are marked completed in Remember.
    int completeMissing(const QSet<QString> &fetchedProjects, const QSet<QString> &seenTasks);
    // Removes the spike's "Remember Sync teszt" folder and its entries.
    void removeSpikeFolder(QString *log);
    int mappedCount() const;

private:
    bb::pim::notebook::Notebook notesFolder() const;
    bool isPlaced(const bb::pim::notebook::NotebookEntryId &id,
                  const bb::pim::notebook::NotebookId &folder, bool isNote) const;
    bool removeEntry(const bb::pim::notebook::NotebookEntryId &id, QString *log);
    QSet<QString> mappedEntryIds();
    bb::pim::notebook::NotebookService *m_service;
    QSettings m_settings;
};

#endif
