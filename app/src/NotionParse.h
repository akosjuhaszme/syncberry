// SPDX-License-Identifier: MIT
#ifndef NOTIONPARSE_H
#define NOTIONPARSE_H

#include <QString>
#include <QVariantMap>

struct NotionPage {
    QString id;
    QString title;
    QString edited; // Notion's last_edited_time as sent, only accurate to the minute
    bool trashed;
    QString text;   // plain text, filled in by notionFetch()
    NotionPage() : trashed(false) {}
};

// A page object of the Notion API (version 2026-03-11). The id is empty if it is none.
NotionPage notionParsePage(const QVariantMap &m);
// Plain text of Notion's "enhanced markdown" (v1), as readable in Remember.
QString notionMarkdownToText(const QString &markdown);

#endif
