// SPDX-License-Identifier: MIT
#ifndef SYNCCONTROLLER_H
#define SYNCCONTROLLER_H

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
#include <QSettings>
#include <QString>
#include <QStringList>

// QML-facing controller: token setting, TickTick <-> Remember sync, log.
class SyncController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool hasToken READ hasToken NOTIFY tokenChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString log READ log NOTIFY logChanged)
    Q_PROPERTY(QString lastSync READ lastSync NOTIFY busyChanged)
    Q_PROPERTY(bool writeBack READ writeBack NOTIFY writeBackChanged)
    // Changes waiting for the user's approval because they are many or old.
    Q_PROPERTY(int pending READ pending NOTIFY writeBackChanged)
public:
    explicit SyncController(QObject *parent = 0);

    bool hasToken() const;
    bool busy() const { return m_busy; }
    QString log() const; // newest line first
    QString lastSync() const;

    bool writeBack() const;
    int pending() const { return m_pending; }

    // Turning write-back on first tries it on a throwaway TickTick tasks.
    Q_INVOKABLE void enableWriteBack();
    Q_INVOKABLE void disableWriteBack();
    Q_INVOKABLE void sendPending();
    Q_INVOKABLE void restoreDeleted();
    Q_INVOKABLE void tagProbe();
    Q_INVOKABLE void setToken(const QString &token);
    Q_INVOKABLE void clearToken();
    Q_INVOKABLE void syncNow();
    Q_INVOKABLE void copyLog();

signals:
    void tokenChanged();
    void busyChanged();
    void logChanged();
    void writeBackChanged();

private slots:
    void onProjectsReply();
    void onProjectDataReply();
    void onAutoSync();
    void onMissingChecked();
    void onChangesSent();
    void onSelfTestDone();

private:
    void get(const QString &path, const char *slot);
    void fetchNextProject();
    void finish(bool ok);
    void checkMissing();
    void collectNewAndSend();
    void sendChanges();
    void setWritable(const QStringList &works);
    QStringList writable() const;
    void append(const QString &line);
    bool checkReply(QObject *watcher, QByteArray *body);

    bool m_tlsReady;
    bool m_tlsLogged;
    bb::pim::notebook::NotebookService *m_service;
    RememberStore m_store;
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
    int m_approved; // changes the user approved for the running sync
    QTimer m_autoTimer;
};

#endif
