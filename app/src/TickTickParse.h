// SPDX-License-Identifier: MIT
#ifndef TICKTICKPARSE_H
#define TICKTICKPARSE_H

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>

struct TtProject {
    QString id;
    QString name;
    bool isNote;   // kind == "NOTE"
    bool closed;   // archived list
};

struct TtTask {
    QString id;
    QString projectId;
    QString title;
    QString text;      // content/desc + checklist items, plain text
    QDateTime due;     // invalid if none
    bool completed;
    QString kind;      // "TEXT", "NOTE" or "CHECKLIST"; empty if the API left it out
    bool isNote;       // kind == "NOTE"; notes can also live in ordinary task lists
    QStringList tags;  // as shown on the phone (spaces become '_')
    bool repeating;
    // For writing back:
    QStringList rawTags; // the tags as TickTick stores them, in the order of tags
    bool textEditable;   // the text is exactly the "content" field
    bool hasItems;       // checklist
    QString timeZone;    // IANA name
    TtTask() : completed(false), isNote(false), repeating(false), textEditable(false), hasItems(false) {}
};

// TickTick dates look like "2019-11-13T03:00:00+0000". Returns local time, invalid on error.
QDateTime ttParseDate(const QString &s);
QList<TtProject> ttParseProjects(const QVariant &json);
// The body of GET /project/{id}/data: {"project":{...},"tasks":[...]}.
QList<TtTask> ttParseProjectData(const QVariant &json);
// One task object, e.g. the body of GET /project/{id}/task/{id}.
TtTask ttParseTask(const QVariantMap &m);
// Fingerprint of everything SyncBerry shows from a task: differs when TickTick changed.
QString ttFingerprint(const TtTask &task);
// UTC, in the format TickTick uses.
QString ttFormatDate(const QDateTime &dt);
// Compact JSON. Whole numbers are always written without a fraction or exponent.
QByteArray ttToJson(const QVariant &v);

// Splits "text\n\n#tag1 #tag2" into text and tags (without '#'). Only a last
// line made up entirely of #words counts as tags.
void ttSplitTags(const QString &text, QString *body, QStringList *tags);

// Text of an HTML entry with its line breaks. Remember turns an entry into HTML
// when it is created or edited there; checkboxes become the marks used above.
QString ttHtmlToText(const QString &html);
// The structure of an HTML entry for the log: style sheets dropped, every letter
// and digit of the text replaced by 'x'.
QString ttHtmlSkeleton(const QString &html);

#endif
