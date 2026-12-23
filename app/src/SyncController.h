// SPDX-License-Identifier: MIT
#ifndef SYNCCONTROLLER_H
#define SYNCCONTROLLER_H

#include "RememberStore.h"
#include "TickTickParse.h"
#include "TickTickWrite.h"
#include "TlsHttp.h"

#include <QList>
#include <QMap>
#include <QtCore/QFutureWatcher>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QSettings>
#include <QString>

// QML-facing controller: token setting, TickTick <-> Remember sync, log.
class SyncController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool hasToken READ hasToken NOTIFY tokenChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString log READ log NOTIFY logChanged)
    Q_PROPERTY(QString lastSync READ lastSync NOTIFY busyChanged)
    Q_PROPERTY(bool writeBack READ writeBack NOTIFY writeBackChanged)
    // Completions waiting for the user's approval because there are many of them.
    Q_PROPERTY(int pending READ pending NOTIFY writeBackChanged)
public:
    explicit SyncController(QObject *parent = 0);

    bool hasToken() const;
    bool busy() const { return m_busy; }
    QString log() const { return m_log; }
    QString lastSync() const;

    bool writeBack() const;
    int pending() const { return m_pending; }

    // Turning write-back on first tries it on a throwaway TickTick task.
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
    void onCompletionsSent();
    void onSelfTestDone();

private:
    void get(const QString &path, const char *slot);
    void fetchNextProject();
    void finish(bool ok);
    void sendCompletions();
    void append(const QString &line);
    bool checkReply(QObject *watcher, QByteArray *body);

    bool m_tlsReady;
    bool m_tlsLogged;
    bb::pim::notebook::NotebookService *m_service;
    RememberStore m_store;
    QSettings m_settings;
    bool m_busy;
    QString m_log;

    QList<TtProject> m_queue;
    TtProject m_current;
    QSet<QString> m_fetchedProjects;
    QSet<QString> m_seenTasks;
    int m_written;
    QMap<QString, int> m_kinds; // TickTick kind -> count, for the log
    int m_errors;
    PhoneChanges m_changes;
    int m_pending;
    int m_approved; // completions the user approved for the running sync
    QTimer m_autoTimer;
};

#endif
