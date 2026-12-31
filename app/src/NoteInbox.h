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
    QString entry;       // id of the entry in Remember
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

// Notes of one service in Remember. Only the built-in notes folder of Remember holds real notes
// (in all others they look like tasks), so the notes of every service are there. A new one goes
// to the service whose tag is written in it: "#notion", "#icloud". Remember's own tags would be
// nicer, but apps can neither read nor set them.
class NoteInbox
{
public:
    // kind: the tag, and the settings: "<kind>New/<entry id>" = state, "inbox/<kind>" = the folder
    // of its own that the service had up to 0.12.0
    NoteInbox(bb::pim::notebook::NotebookService *service, const char *kind)
        : m_service(service), m_kind(kind) {}

    // What is waiting. Call right before the notes are sent: they count as sent from now on.
    QList<NewNote> take(QString *log);
    // Marks a sent entry with this first line. The result is invalid if it was not sent, or
    // could not be marked; the note then arrives from the service like any other.
    bb::pim::notebook::NotebookEntry settle(const NewNoteResult &result, const QString &mark, QString *log);

    // Emptying the old folder: goHome() each linked note, link the copy, delete the old one,
    // then leaveFolder() for all others.
    bool inOldFolder(const bb::pim::notebook::NotebookEntry &note) const;
    bb::pim::notebook::NotebookEntry goHome(const bb::pim::notebook::NotebookEntry &note, bool withTag = false);
    void leaveFolder(QString *log);

private:
    QString stateKey(const QString &entry) const;
    NewNote read(const bb::pim::notebook::NotebookEntry &entry, bool *tagged = 0) const;
    bool remove(const bb::pim::notebook::NotebookEntry &entry);

    bb::pim::notebook::NotebookService *m_service;
    QString m_kind;
    QSettings m_settings;
};

#endif
