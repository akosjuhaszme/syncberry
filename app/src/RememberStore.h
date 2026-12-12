// SPDX-License-Identifier: MIT
#ifndef REMEMBERSTORE_H
#define REMEMBERSTORE_H

#include "TickTickParse.h"

#include <QSet>
#include <QSettings>
#include <QStringList>
#include <bb/pim/notebook/NotebookService>

// Writes TickTick data into the native Remember database (one-way, SyncBerry v0.1).
// Remember decides note vs task by the folder: task lists get their own
// folders, NOTE lists go into the built-in "Unfiled Entries - Notes" folder.
class RememberStore
{
public:
    explicit RememberStore(bb::pim::notebook::NotebookService *service);

    // Returns the folder for a TickTick list (created on first use), invalid id on error.
    bb::pim::notebook::NotebookId folderFor(const TtProject &project, QString *log);
    // Creates or updates the Remember entry of a TickTick task. Returns false on error.
    bool upsert(const TtTask &task, const TtProject &project,
                const bb::pim::notebook::NotebookId &folder, QString *log);
    // Tasks of the given lists that are no longer returned by TickTick
    // (completed or deleted there) are marked completed in Remember.
    int completeMissing(const QSet<QString> &fetchedProjects, const QSet<QString> &seenTasks);
    // Removes the spike's "Remember Sync teszt" folder and its entries.
    void removeSpikeFolder(QString *log);
    int mappedCount() const;

private:
    bb::pim::notebook::Notebook notesFolder() const;
    bb::pim::notebook::NotebookService *m_service;
    QSettings m_settings;
};

#endif
