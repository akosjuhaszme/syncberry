// SPDX-License-Identifier: MIT
#ifndef SYNCCONTROLLER_H
#define SYNCCONTROLLER_H

#include "NotionStore.h"
#include "RememberStore.h"
#include "TickTickParse.h"
#include "TickTickWrite.h"
#include "TlsHttp.h"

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

// QML-facing controller: token setting, TickTick and Notion <-> Remember sync, log.
class SyncController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool hasToken READ hasToken NOTIFY tokenChanged)
    Q_PROPERTY(bool hasNotion READ hasNotion NOTIFY tokenChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString log READ log NOTIFY logChanged)
    Q_PROPERTY(QString lastSync READ lastSync NOTIFY busyChanged)
    // When the system last started the background program, empty if never.
    Q_PROPERTY(QString lastWake READ lastWake NOTIFY busyChanged)
    // Empty until the background program has finished a sync.
    Q_PROPERTY(QString lastBackground READ lastBackground NOTIFY busyChanged)
    Q_PROPERTY(bool writeBack READ writeBack NOTIFY writeBackChanged)
    // Changes waiting for the user's approval because they are many or old.
    Q_PROPERTY(int pending READ pending NOTIFY writeBackChanged)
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
    bool busy() const { return m_busy; }
    QString log() const; // newest line first
    QString lastSync() const;
    QString lastBackground() const;
    QString lastWake() const;
    // Syncs unless there was a sync recently; ends with backgroundDone().
    void syncInBackground();
    // Call before leaving in the middle of a sync.
    void abandon();

    bool writeBack() const;
    int pending() const { return m_pending + m_pendingNotion; }

    // The first time this tries writing on throwaway TickTick tasks; the result
    // is kept, so turning write-back off and on again creates none.
    Q_INVOKABLE void enableWriteBack();
    Q_INVOKABLE void disableWriteBack();
    Q_INVOKABLE void sendPending();
    Q_INVOKABLE void restoreDeleted();
    Q_INVOKABLE void setToken(const QString &token);
    Q_INVOKABLE void clearToken();
    Q_INVOKABLE void setNotionToken(const QString &token);
    Q_INVOKABLE void clearNotionToken();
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
    void backgroundDone();

private slots:
    void onProjectsReply();
    void onProjectDataReply();
    void onAutoSync();
    void onMissingChecked();
    void onChangesSent();
    void onSelfTestDone();
    void onNotionFetched();

private:
    void get(const QString &path, const char *slot);
    void fetchNextProject();
    void finish(bool ok); // the TickTick part is done, Notion is next
    void done(bool ok);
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
    bool m_tickTickOk;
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
    int m_heldDeletes; // entries deleted in TickTick, waiting for approval
    int m_pending;
    int m_pendingNotion; // edited notes waiting for approval
    int m_pendingBefore; // when the running sync started
    QTime m_started;
    int m_approvedNotion;
    int m_approved; // changes the user approved for the running sync
    QTimer m_autoTimer;
};

#endif
