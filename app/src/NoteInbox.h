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

// The folder in Remember with the notes of one service. What the user adds there becomes a new
// note of the service. Remember knows folders for tasks and folders for notes; which one it is
// can only be said when it is made. Up to 0.12.0 it was one for tasks, which is emptied now.
// If the phone makes no folder for notes, the built-in one is used, and only notes with the tag
// "#notion" or "#icloud" in the text are sent. That tag also works there otherwise.
class NoteInbox
{
public:
    // kind: the tag, and used in the settings: "inbox/<kind>" = folder id, "inboxOld/<kind>" =
    // the folder for tasks, "<kind>New/<entry id>" = state
    NoteInbox(bb::pim::notebook::NotebookService *service, const char *kind, const char *name)
        : m_service(service), m_kind(kind), m_name(name) {}

    void makeFolder(QString *log);
    // Name of the folder, empty if the service has none of its own.
    QString folderName() const;
    // A note there needs no line that says where it is from. In the built-in folder it does.
    bool ownFolder() const;
    // Where notes go: the built-in notes folder if there is no other.
    bb::pim::notebook::NotebookId folder() const;
    // Around adding a note that came from the service, until it is linked. If the program is
    // killed in between, the note is taken for one of the user's and sent back as a new one.
    void adding(const QString &title, const QString &text);
    void added();
    // The service no longer has this note, but the phone does. It is not a new one.
    void keep(const bb::pim::notebook::NotebookEntry &note);

    // What is waiting. Call right before the notes are sent: they count as sent from now on.
    QList<NewNote> take(QString *log);
    // Takes the tag off a sent entry and gives it this first line, if any. The result is invalid if it was not sent, or
    // could not be marked; the note then arrives from the service like any other.
    bb::pim::notebook::NotebookEntry settle(const NewNoteResult &result, const QString &mark, QString *log);

    // Moving notes to the folder: bring() each linked one that mustMove(), link the copy, delete
    // the old one, then emptyOld() for what is not linked.
    bool mustMove(const bb::pim::notebook::NotebookEntry &note) const;
    bb::pim::notebook::NotebookEntry bring(const bb::pim::notebook::NotebookEntry &note, const QString &text);
    void emptyOld(QString *log);
    void brought(); // from now on the user may move notes elsewhere

private:
    QString stateKey(const QString &entry) const;
    void removeHalfAdded();
    bb::pim::notebook::NotebookEntry copyTo(const bb::pim::notebook::NotebookEntry &note, const QString &text,
                                            const bb::pim::notebook::NotebookId &folder);
    NewNote read(const bb::pim::notebook::NotebookEntry &entry, bool *tagged = 0) const;
    bool remove(const bb::pim::notebook::NotebookEntry &entry);

    bb::pim::notebook::NotebookService *m_service;
    QString m_kind;
    const char *m_name;
    QSettings m_settings;
};

#endif
