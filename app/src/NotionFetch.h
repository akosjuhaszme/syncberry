// SPDX-License-Identifier: MIT
#ifndef NOTIONFETCH_H
#define NOTIONFETCH_H

#include "NotionParse.h"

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
    int budgetMs;                 // starts no further request after this time
    NotionJob() : budgetMs(0) {}
};

struct NotionResult {
    QList<NotionSent> sent;
    QList<NotionPage> changed;  // new or edited, with their text
    QSet<QString> seen;         // every page shared with the connection
    QStringList trashed;        // known pages that are in Notion's trash
    QStringList unshared;       // known pages the connection cannot see any more
    int waiting;                // changed pages left for the next sync
    int failed;                 // pages that could not be read
    QString error;              // the list of pages could not be read
    QString tlsInfo;
    NotionResult() : waiting(0), failed(0) {}
};

// Sends the edits, then reads the pages shared with a Notion connection. An edit of
// a page that changed in Notion too is not sent; the page is then among the changed ones.
// Blocking, for a worker thread; no other TlsHttp request may run meanwhile.
NotionResult notionFetch(const NotionJob &job);

#endif
