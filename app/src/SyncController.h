// SPDX-License-Identifier: MIT
#ifndef SYNCCONTROLLER_H
#define SYNCCONTROLLER_H

#include "IcloudStore.h"
#include "NotionStore.h"
#include "RememberStore.h"
#include "TickTickParse.h"
#include "TickTickWrite.h"
#include "TlsHttp.h"

#include <QDateTime>
#include <QList>
#include <QMap>
#include <QPair>
#include <QtCore/QFutureWatcher>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QTime>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QVariant>

// QML-facing controller: accounts, TickTick and Notion <-> Remember sync, iCloud -> Remember, log.
class SyncController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool hasToken READ hasToken NOTIFY tokenChanged)
    Q_PROPERTY(bool hasNotion READ hasNotion NOTIFY tokenChanged)
    // Titles of the pages new notes can go under, and the chosen one (empty if none).
    Q_PROPERTY(QStringList notionPages READ notionPages NOTIFY tokenChanged)
    Q_PROPERTY(QString notionPlace READ notionPlace NOTIFY tokenChanged) // where new notes go, "" if not known yet
    Q_PROPERTY(int notionPlaceIndex READ notionPlaceIndex NOTIFY tokenChanged)
    Q_PROPERTY(bool notionAskPlace READ notionAskPlace NOTIFY tokenChanged) // there is a "Notes", but it may not be private
    Q_PROPERTY(bool notionNeedsParent READ notionNeedsParent NOTIFY tokenChanged) // new notes wait for the choice
    // The token is an internal connection's, so only pages shared with it arrive.
    Q_PROPERTY(bool notionShared READ notionShared NOTIFY tokenChanged)
    // A service was connected, but what to sync from it is not chosen yet.
    Q_PROPERTY(bool mustChoose READ mustChoose NOTIFY tokenChanged)
    Q_PROPERTY(QString waitingFor READ waitingFor NOTIFY tokenChanged) // names of the services it is about
    Q_PROPERTY(bool notionWaits READ notionWaits NOTIFY tokenChanged)
    Q_PROPERTY(QString listsMessage READ listsMessage NOTIFY tokenChanged) // what went wrong in loadLists()
    Q_PROPERTY(bool connected READ connected NOTIFY tokenChanged) // anything to sync with
    Q_PROPERTY(bool hasIcloud READ hasIcloud NOTIFY tokenChanged)
    // "" (not used), "code" (waiting for Apple's code), "ok" or "ended" (sign in again)
    Q_PROPERTY(QString icloud READ icloud NOTIFY tokenChanged)
    Q_PROPERTY(QString icloudAccount READ icloudAccount NOTIFY tokenChanged)
    Q_PROPERTY(QString icloudMessage READ icloudMessage NOTIFY tokenChanged)
    Q_PROPERTY(bool icloudNotes READ icloudNotes NOTIFY tokenChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString log READ log NOTIFY logChanged)
    // Folders with the notes of the services, empty if a service has none of its own
    Q_PROPERTY(QString notionFolder READ notionFolder NOTIFY busyChanged)
    Q_PROPERTY(QString icloudFolder READ icloudFolder NOTIFY busyChanged)
    Q_PROPERTY(QString lastSync READ lastSync NOTIFY busyChanged)
    // When the system last started the background program, empty if never.
    Q_PROPERTY(QString lastWake READ lastWake NOTIFY busyChanged)
    // Empty until the background program has finished a sync.
    Q_PROPERTY(QString lastBackground READ lastBackground NOTIFY busyChanged)
    Q_PROPERTY(bool writeBack READ writeBack NOTIFY writeBackChanged)
    // Changes waiting for the user's approval because they are many or old.
    Q_PROPERTY(int pending READ pending NOTIFY writeBackChanged)
    Q_PROPERTY(QString pendingList READ pendingList NOTIFY writeBackChanged) // one per line
public:
    enum Mode {
        Foreground, // the app: syncs at start, on request and by its own timer
        Background  // the headless program: one sync, only noteworthy log lines
    };
    explicit SyncController(Mode mode, QObject *parent = 0);

    // Minutes between two automatic syncs, 0 if turned off.
    static int interval(const QSettings &settings);

    bool hasToken() const;
    bool hasNotion() const;
    QStringList notionPages() const;
    QString notionPlace() const;
    int notionPlaceIndex() const;
    bool notionAskPlace() const;
    bool notionNeedsParent() const;
    bool notionShared() const;
    QByteArray notionToken() const;
    bool mustChoose() const { return !waitingFor().isEmpty(); }
    QString waitingFor() const;
    bool notionWaits() const;
    QString listsMessage() const { return m_listsMessage; }
    // What there is to choose from: [{kind, name, automatic, items: [{id, name, on}]}].
    Q_INVOKABLE QVariantList choices() const;
    // Asks the services for their lists; choices() is up to date when it is no longer busy.
    Q_INVOKABLE void loadLists();
    // chosen: the ids with a check mark, one per line. automatic: new ones too.
    Q_INVOKABLE void saveChoice(const QString &kind, bool automatic, const QString &chosen);
    Q_INVOKABLE void setNotionParent(int index);
    bool hasIcloud() const { return icloud() == "ok"; }
    bool connected() const { return hasToken() || hasNotion() || hasIcloud(); }
    QString icloud() const;
    QString icloudAccount() const;
    QString icloudMessage() const { return m_icloudMessage; }
    bool icloudNotes() const;
    bool busy() const { return m_busy; }
    QString log() const; // newest line first
    QString lastSync() const;
    QString notionFolder() const { return m_notion.folderName(); }
    QString icloudFolder() const { return m_icloud.folderName(); }
    QString lastBackground() const;
    QString lastWake() const;
    // Syncs unless there was a sync recently; ends with backgroundDone().
    void syncInBackground();
    // Call before leaving in the middle of a sync.
    void abandon();
    // The phone had stopped this process (seconds). A running sync is started again,
    // because its connections are dead and what it loaded may be out of date.
    void resumed(int ranFor, int pausedFor);

    bool writeBack() const;
    QString pendingList() const;
    int pending() const { return m_pending + m_pendingNotion; }

    // The first time this tries writing on throwaway TickTick tasks; the result
    // is kept, so turning write-back off and on again creates none.
    Q_INVOKABLE void enableWriteBack();
    Q_INVOKABLE void disableWriteBack();
    Q_INVOKABLE void sendPending();
    Q_INVOKABLE void restoreDeleted();
    // Everything in Remember into a text file in Documents/SyncBerry backup.
    Q_INVOKABLE void saveRemember();
    Q_INVOKABLE void setToken(const QString &token);
    Q_INVOKABLE void clearToken();
    Q_INVOKABLE void setNotionToken(const QString &token);
    Q_INVOKABLE void clearNotionToken();
    // The password is only kept in memory until the sign-in is complete.
    Q_INVOKABLE void icloudSignIn(const QString &account, const QString &password);
    Q_INVOKABLE void icloudSubmitCode(const QString &code);
    Q_INVOKABLE void icloudSendSms();
    Q_INVOKABLE void icloudSignOut();
    Q_INVOKABLE void setIcloudNotes(bool on);
    Q_INVOKABLE void copyLog();

public slots:
    void syncNow();
    void note(const QString &line) { append(line); }
    // Shows what the background program did meanwhile.
    void refresh();

signals:
    void tokenChanged();
    void busyChanged();
    void logChanged();
    void writeBackChanged();
    void approvalNeeded(int changes);
    void signInNeeded();
    void backgroundDone();

private slots:
    void startAgain();
    void onProjectsReply();
    void onProjectDataReply();
    void onAutoSync();
    void onMissingChecked();
    void onChangesSent();
    void onSelfTestDone();
    void onNotionFetched();
    void onIcloudSignIn();
    void onIcloudFetched();
    void onListsLoaded();

private:
    void get(const QString &path, const char *slot);
    void fetchNextProject();
    void finish(bool ok); // the TickTick part is done, Notion is next
    void syncIcloud(bool ok); // the last part
    void startIcloudSignIn(int step, const QString &code);
    void endIcloudSignIn();
    void done(bool ok);
    bool step(const QString &name);
    void overtaken();
    void updateLists(const QString &kind, QStringList lists);
    void checkMissing();
    void collectNewAndSend();
    void sendChanges();
    void setWritable(const QStringList &works);
    QStringList writable() const;
    void append(const QString &line);
    void routine(const QString &line); // left out of the log in the background
    void loadLog();
    bool lock();
    void unlock();
    bool isDue() const;
    bool checkReply(QObject *watcher, QByteArray *body);

    const Mode m_mode;
    bool m_tlsReady;
    bool m_tlsLogged;
    bb::pim::notebook::NotebookService *m_service;
    RememberStore m_store;
    NotionStore m_notion;
    IcloudStore m_icloud;
    bool m_tickTickOk;
    bool m_othersOk; // TickTick and Notion
    QString m_icloudMessage;
    QString m_listsMessage;
    QString m_icloudPassword; // only during the sign-in
    QVariantMap m_icloudSignIn; // the unfinished session
    QSettings m_settings;
    bool m_busy;
    QStringList m_log; // oldest line first

    QList<TtProject> m_queue;
    TtProject m_current;
    QSet<QString> m_fetchedProjects;
    QSet<QString> m_seenTasks;
    int m_written;
    QMap<QString, int> m_kinds; // TickTick kind -> count, for the log
    int m_errors;
    PhoneChanges m_changes;
    QMap<QString, bb::pim::notebook::NotebookId> m_folders; // synced task lists
    QStringList m_closedProjects;
    QStringList m_missing; // "task id|project id", see RememberStore::missingTasks()
    QSet<QString> m_knownProjects; // every list TickTick has, closed ones too
    QSet<QString> m_goneLists;     // lists with entries on the phone that TickTick no longer has
    QStringList m_waiting;         // changes waiting for approval, for the user
    bool m_decided;                // whether this sync got as far as deciding about them
    bool m_paused;
    QDateTime m_startedAt;
    QString m_step;
    QStringList m_heldDeletes; // entries deleted in TickTick, waiting for approval
    int m_pending;
    int m_pendingNotion; // edited notes waiting for approval
    int m_pendingBefore; // when the running sync started
    QTime m_started;
    int m_approvedNotion;
    int m_approved; // changes the user approved for the running sync
    QTimer m_autoTimer;
};

#endif
