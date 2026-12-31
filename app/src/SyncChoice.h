// SPDX-License-Identifier: MIT
#ifndef SYNCCHOICE_H
#define SYNCCHOICE_H

#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <bb/pim/notebook/NotebookService>

// Which lists, folders or pages of a service the user wants on the phone.
// Kinds: "ticktick" (lists), "notion" (top pages and databases), "icloud"
// (reminder lists), "icnotes" (folders of notes).
struct SyncChoice {
    bool automatic; // what the user has not decided on, so new ones too
    QSet<QString> on, off;
    SyncChoice() : automatic(true) {}

    bool all() const { return automatic && off.isEmpty(); }
    // The way up from an item: the nearest one the user decided on counts.
    bool allows(const QStringList &way) const;
    bool allows(const QString &id) const { return allows(QStringList(id)); }

    static SyncChoice load(const QString &kind);
    // Asks the next sync to take what was left out off the phone.
    void save(const QString &kind) const;
};

// The user has to choose before this service is synced for the first time.
bool choicePending(const QString &kind);
void askForChoice(const QString &kind);
// Lists as "<id>|<name>", as the service last named them.
QStringList knownLists(const QString &kind);
void setKnownLists(const QString &kind, const QStringList &lists);

// Deletes a folder made by SyncBerry if it has no entry. Its id is stored under this key.
void removeEmptyFolder(bb::pim::notebook::NotebookService *service, const QString &key);

#endif
