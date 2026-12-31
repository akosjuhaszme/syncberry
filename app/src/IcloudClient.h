// SPDX-License-Identifier: MIT
#ifndef ICLOUDCLIENT_H
#define ICLOUDCLIENT_H

#include "IcloudParse.h"
#include "NoteInbox.h"
#include "SyncChoice.h"
#include "TlsHttp.h"

#include <QElapsedTimer>
#include <QList>
#include <QMap>
#include <QSet>
#include <QStringList>

// Sends one request; replaced by a fake Apple in the host tests.
struct IcTransport {
    virtual ~IcTransport() {}
    virtual TlsHttpResult request(const char *method, const std::string &host, const std::string &path,
                                  const std::vector<std::string> &headers, const std::string &body) = 0;
};

struct IcJob {
    QVariantMap state;            // the session, see IcClient::state()
    QMap<QString, QString> known; // record name -> stamp of the version on the phone
    QSet<QString> skip;           // deleted on the phone
    QList<NewNote> fresh;         // written on the phone, to become new notes
    bool notes;                   // notes too, not only reminders
    SyncChoice lists, folders;    // of reminders, of notes
    bool listOnly;                // only find out what there is to choose from
    int budgetMs;                 // starts no further request after this time
    QString from;                 // IcResult::next of the last sync: where to begin
    IcJob() : notes(true), listOnly(false), budgetMs(0) {}
};

struct IcResult {
    QVariantMap state;
    QMap<QString, QString> lists; // record name -> name
    QMap<QString, QString> folders; // folders that hold notes -> name, if they were looked at
    QStringList empty;            // names of the lists without an open reminder
    QMap<QString, QString> repeats; // reminder -> its repetition in words
    QList<IcItem> items;          // reminders, and new or changed notes
    QList<NewNoteResult> created;
    int reminders, notes;         // how many Apple has
    int locked;                   // notes locked with a password, never read
    int unreadable;
    int waiting;                  // left for the next sync
    bool late;                    // the time was up before everything was read, which is no error
    QString next;                 // then: the list to begin with next time, or "notes"
    bool signInAgain;
    QString error;
    IcResult() : reminders(0), notes(0), locked(0), unreadable(0), waiting(0), late(false), signInAgain(false) {}
};

// Apple has no public interface for Reminders and Notes, so this uses the web
// services behind icloud.com with the user's own account. The protocol facts come
// from pyicloud (MIT). Blocking, for a worker thread.
class IcClient
{
public:
    enum Outcome {
        Ok,
        NeedCode,    // the password was right, Apple wants the six-digit code
        SignInAgain, // the session has ended
        Failed       // may work later, see error()
    };
    IcClient(IcTransport *http, const QVariantMap &state);

    // The password goes no further than this object: Apple gets a proof of it.
    Outcome signIn(const QString &appleId, const QString &password);
    // Asks for a text message instead of the code on the user's Apple devices.
    Outcome sendSms();
    // The password is needed again for some accounts, nothing is sent of it.
    Outcome submitCode(const QString &code, const QString &password);
    // Checks the session and renews its cookies if needed.
    Outcome open();
    IcResult fetch(const IcJob &job);

    // Everything needed to go on later, without the password. Keep it private:
    // it opens the account's iCloud data until the session ends.
    QVariantMap state() const { return m_state; }
    QString error() const { return m_error; }

private:
    struct Reply {
        int status;
        QByteArray body;
        QVariantMap json;
        QString error;
        QMap<QString, QString> headers; // lower-case names, no cookies
        Reply() : status(0) {}
        bool ok() const { return status >= 200 && status < 300; }
    };
    Reply send(const char *method, const QString &host, const QString &path, const QStringList &headers, const QByteArray &body);
    Reply auth(const char *method, const QString &path, const QVariant &json, bool srp = false);
    Reply setup(const QString &path, const QVariant &json);
    Reply query(const char *container, const char *operation, const QVariantMap &body);
    Outcome fail(const QString &what, const Reply &r);
    Outcome accountLogin();
    Outcome trust();
    Outcome escrow(const QString &password);
    bool challenge(const Reply &r, const QString &user, const QString &password, const std::string &a, QVariantMap *proof);
    void keepCookies(const QString &host, const QString &line);
    QString cookiesFor(const QString &host) const;
    bool absorb(const QVariantMap &account);
    QByteArray longText(const QVariantMap &record);
    bool readable(const Reply &r, const char *what, IcResult *result);
    bool fetchReminders(const IcJob &job, IcResult *result);
    void createNotes(IcJob *job, IcResult *result);
    NewNoteResult createNote(const NewNote &note, bool *stop, IcResult *result);
    bool fetchFolders(const QSet<QString> &used, IcResult *result, QMap<QString, QString> *parents);
    bool fetchNotes(const IcJob &job, IcResult *result);
    bool lookup(const char *container, const char *zone, const QStringList &records, const QStringList &keys,
                IcResult *result, QVariantList *out);
    bool timeLeft(const IcJob &job) const { return m_clock.elapsed() < job.budgetMs; }

    IcTransport *m_http;
    QVariantMap m_state;
    QString m_error;
    QElapsedTimer m_clock;
};

#endif
