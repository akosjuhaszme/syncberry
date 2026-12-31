// SPDX-License-Identifier: MIT
#ifndef NOTIONPARSE_H
#define NOTIONPARSE_H

#include <QList>
#include <QString>
#include <QVariantMap>

struct NotionPage {
    QString id;
    QString title;
    QString edited; // Notion's last_edited_time as sent, only accurate to the minute
    QString created;
    QString parent; // "p:<page id>", "d:<database>", "s:<data source>", "b:<block>", empty at the top
    bool trashed;
    QString text;   // plain text, filled in by notionFetch()
    NotionPage() : trashed(false) {}
};

// A page object of the Notion API (version 2026-03-11). The id is empty if it is none.
NotionPage notionParsePage(const QVariantMap &m);
// What a page, database, data source or block is in, see NotionPage::parent.
QString notionParent(const QVariantMap &m);
// The title of a database or a data source.
QString notionTitle(const QVariantMap &m);

// Plain text together with the place in the markdown each character comes from.
struct NotionText {
    enum Origin {
        Plain,
        Raw,      // inline code, where nothing is escaped
        Generated // stands for a tag, an address or a mention: cannot be edited
    };
    QString text;
    QList<int> from, to; // per character
    QList<char> origin;
    QList<int> token;    // characters generated together share a number
    bool special;        // holds a link, a mention, an image or another tag
    NotionText() : special(false) {}
    void add(const QString &s, int start, int end, Origin origin, int tokenId);
};

// A line as shown in Remember. Positions are offsets in the markdown.
struct NotionLine {
    enum Kind { Text, Code, Fixed }; // Fixed: tables, formulas and empty blocks
    Kind kind;
    QString text;             // with indentation and mark
    QString mark;             // checkbox or bullet, as shown
    int depth;                // tabs in front
    int start, end;           // the line of markdown
    int blockStart, blockEnd; // the same, or the whole code block or table
    int prefix;               // where "- ", "## " etc. start, -1 for a line after a <br>
    int bodyStart, bodyEnd;
    bool part;                // only a part of its line of markdown, separated by <br>
    bool opensBlock;          // title of a toggle, its content follows
    NotionText body;          // only for Text
    NotionLine() : kind(Text), depth(0), start(0), end(0), blockStart(0), blockEnd(0), prefix(0),
                   bodyStart(0), bodyEnd(0), part(false), opensBlock(false) {}
};

QList<NotionLine> notionLines(const QString &markdown);
// Plain text of Notion's "enhanced markdown" (v1), as readable in Remember.
QString notionMarkdownToText(const QString &markdown);


// The text of the note for a page: starts with a line that tells where it is from,
// because Remember shows the first line under the title in its lists.
QString notionNoteText(const QString &pageText);
// The reverse; that line may be anywhere, up to 0.7.0 it was the last one.
QString notionPageText(const QString &noteText);
// Equal for notes that differ only in spacing or the line above.
QString notionHash(const QString &title, const QString &noteText);
// As stored up to 0.7.0.
QString notionOldNoteText(const QString &pageText);
QString notionOldHash(const QString &title, const QString &noteText);

#endif
