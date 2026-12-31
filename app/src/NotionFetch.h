// SPDX-License-Identifier: MIT
#ifndef NOTIONFETCH_H
#define NOTIONFETCH_H

#include "NoteInbox.h"
#include "NotionParse.h"
#include "SyncChoice.h"

#include <QByteArray>
#include <QList>
#include <QMap>
#include <QSet>
#include <QStringList>

// A note edited on the phone.
struct NotionEdit {
    QString id;
    QString title, text;  // on the phone, the text without the line that names Notion
    QString hash;         // of the note as it is now
    QString baseHash;     // of the note as SyncBerry wrote it last
    QString baseEdited;   // last_edited_time of the page it was written from
};

struct NotionSent {
    QString id, title, hash;
    QString problem;     // empty if Notion has the edit now
    bool wrote;
    bool keepTrying;     // the problem may go away by itself
    NotionSent() : wrote(false), keepTrying(false) {}
};

struct NotionJob {
    QByteArray token;
    QByteArray caFile;
    QMap<QString, QString> known; // page id -> last_edited_time of the version on the phone
    QSet<QString> skip;           // deleted on the phone
    QSet<QString> unshared;       // known pages not to be asked for one by one again
    QList<NotionEdit> edits;      // to be sent to Notion
    QList<NewNote> fresh;         // written on the phone, to become new pages
    QString parent;               // where they go, chosen by the user: see NotionResult::places, may be empty
    bool findPlace;               // look where new notes go even if there are none
    bool askOwner;                // find out what kind of token it is
    SyncChoice choice;
    bool listOnly;                // only find out what there is to choose from
    bool refresh;                 // ask again what the databases are in
    QMap<QString, QString> nodes; // NotionResult::nodes of the last sync
    int budgetMs;                 // starts no further request after this time
    NotionJob() : findPlace(false), askOwner(false), listOnly(false), refresh(false), budgetMs(0) {}
};

struct NotionResult {
    QList<NotionSent> sent;
    QList<NotionPage> changed;  // new or edited, with their text
    QSet<QString> seen;         // every page shared with the connection
    QStringList trashed;        // known pages that are in Notion's trash
    QStringList unshared;       // known pages the connection cannot see any more
    QList<NewNoteResult> created;
    QStringList roots;          // "<id>|<title>" of the top pages and databases, if they were looked at
    QMap<QString, QString> nodes; // what is not a listed page: see NotionPage::parent -> "<its parent>|<title>"
    QStringList leftOut;        // pages on the phone the user does not want there
    int undecided;              // new pages whose top page is not known yet
    // Where new notes could go, as "<place>|<title>", if it was looked at. A place is "p:<page>",
    // "s:<data source of a database>" or "top", the top level of the private section.
    QStringList places;
    QString place;              // where they go, in the same form
    bool askPlace;              // there is a "Notes", but others may see it, or there are several
    bool needsParent;           // there are new notes, but no page for them was chosen
    QString owner;              // "workspace" = an internal connection, sees only shared pages
    int waiting;                // changed pages left for the next sync
    int failed;                 // pages that could not be read
    QStringList unread;         // their titles, each with the reason
    QString error;              // the list of pages could not be read
    QString tlsInfo;
    NotionResult() : undecided(0), askPlace(false), needsParent(false), waiting(0), failed(0) {}
};

// Sends the edits, then reads the pages shared with a Notion connection. An edit of
// a page that changed in Notion too is not sent; the page is then among the changed ones.
// Blocking, for a worker thread; no other TlsHttp request may run meanwhile.
NotionResult notionFetch(const NotionJob &job);

#endif
