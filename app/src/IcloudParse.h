// SPDX-License-Identifier: MIT
#ifndef ICLOUDPARSE_H
#define ICLOUDPARSE_H

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QVariantMap>

// A reminder or a note, as shown in Remember.
struct IcItem {
    QString record;  // CloudKit record name, e.g. "Reminder/5F2B..."
    bool isNote;
    QString list;    // record name of a reminder's list or a note's folder
    QString title, text;
    QDateTime due;   // local time, invalid if none
    QString repeats; // a repeating reminder in words, empty for the others
    bool completed;
    bool gone;       // deleted, in the trash, or a note that was locked
    bool leftOut;    // in a folder the user does not want on the phone
    bool readable;   // false if the content could not be decoded
    QString stamp;   // changes when Apple's version changes
    IcItem() : isNote(false), completed(false), gone(false), leftOut(false), readable(true) {}
};

// A reminder's title or notes, or a note's body: compressed protobuf in base64.
// With marks, checklists and bulleted lists get the marks Remember can show.
// False if it cannot be read.
bool icDocumentText(const QByteArray &base64, bool marks, QString *text);

// A new note's body as Apple stores it: the title is its first line. Empty if too long.
QByteArray icNoteDocument(const QString &title, const QString &text);

// The value of a CloudKit field, invalid if missing.
QVariant icField(const QVariantMap &record, const char *name);
// The record name in a reference field (or the first one of a list of them).
QString icReference(const QVariantMap &record, const char *name);
// A text field that is either plain or base64.
QString icText(const QVariantMap &record, const char *name);

IcItem icParseReminder(const QVariantMap &record);
// A RecurrenceRule record in words, e.g. "Repeats every 2 weeks on Mon, Thu".
QString icRepeats(const QVariantMap &rule);
// Without the text if the record has none (the list of notes leaves it out).
IcItem icParseNote(const QVariantMap &record);

#endif
