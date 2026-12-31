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

// The folder in Remember with the notes of one service. What the user adds there becomes a
// new note of the service. Remember lets only its built-in notes folder hold real notes, so
// here they look like tasks without a date; ticking one off changes nothing at the service.
class NoteInbox
{
public:
    // kind: used in the settings, "inbox/<kind>" = folder id, "<kind>New/<entry id>" = state
    NoteInbox(bb::pim::notebook::NotebookService *service, const char *kind, const char *name)
        : m_service(service), m_kind(kind), m_name(name) {}

    void makeFolder(QString *log);
    // What is waiting. Call right before the notes are sent: they count as sent from now on.
    QList<NewNote> take(QString *log);
    // Marks a sent entry with this first line. The result is invalid if it was not sent, or
    // could not be marked; the note then arrives from the service like any other.
    bb::pim::notebook::NotebookEntry settle(const NewNoteResult &result, const QString &mark, QString *log);
    // Where notes go: the built-in notes folder if there is no other.
    bb::pim::notebook::NotebookId folder() const;
    // Up to 0.11.0 the notes were in the built-in folder. They are brought here once: bring()
    // each, link the copy, delete the old one, and brought() when all are done.
    bool mustBring() const;
    bb::pim::notebook::NotebookEntry bring(const bb::pim::notebook::NotebookEntry &note);
    void brought();

private:
    QString stateKey(const QString &entry) const;
    bool remove(const bb::pim::notebook::NotebookEntry &entry);

    bb::pim::notebook::NotebookService *m_service;
    QString m_kind;
    const char *m_name;
    QSettings m_settings;
};

#endif
