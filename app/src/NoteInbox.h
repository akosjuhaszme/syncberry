// SPDX-License-Identifier: MIT
#ifndef NOTEINBOX_H
#define NOTEINBOX_H

#include <QDateTime>
#include <QList>
#include <QSet>
#include <QSettings>
#include <QString>
#include <bb/pim/notebook/NotebookEntry>
#include <bb/pim/notebook/NotebookId>
#include <bb/pim/notebook/NotebookService>

// Something written on the phone that a service should get as a new note.
struct NewNote {
    QString entry;       // id of the entry in the folder
    QString uuid;        // made on the phone, the same every time this note is sent
    QString title, text;
    QDateTime tried;     // when it was first sent without a clear answer, invalid if never
};

struct NewNoteResult {
    NewNote note;        // as it was sent
    QString remote;      // its id at the service, empty if it is not there
    QString stamp;
    QString problem;
    bool keepTrying;     // the problem may go away by itself
    int status;          // HTTP status, 0 if there was none
    bool unclear;        // the answer got lost, so the service may have it
    NewNoteResult() : keepTrying(true), status(0), unclear(false) {}
};

// Ids of all entries that belong to a task, page or record of one of the services.
QSet<QString> linkedEntries();

// A folder in Remember whose entries become new notes of one service. Remember lets
// only its built-in notes folder hold notes, so an entry here is a task until it was
// sent; then a note in the built-in folder takes its place.
class NoteInbox
{
public:
    // kind: used in the settings, "inbox/<kind>" = folder id, "<kind>New/<entry id>" = state
    NoteInbox(bb::pim::notebook::NotebookService *service, const char *kind, const char *name)
        : m_service(service), m_kind(kind), m_name(name) {}

    void makeFolder(QString *log);
    // What is waiting. Call right before the notes are sent: they count as sent from now on.
    QList<NewNote> take(QString *log);
    // Replaces a sent entry by a note with this text in front. The note is invalid if it was
    // not sent, or if it could not be written; it then arrives like any other note.
    bb::pim::notebook::NotebookEntry settle(const NewNoteResult &result, const QString &mark, QString *log);

private:
    QString stateKey(const QString &entry) const;
    bool remove(const bb::pim::notebook::NotebookEntry &entry);

    bb::pim::notebook::NotebookService *m_service;
    QString m_kind;
    const char *m_name;
    QSettings m_settings;
};

#endif
