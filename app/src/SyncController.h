// SPDX-License-Identifier: MIT
#ifndef SYNCCONTROLLER_H
#define SYNCCONTROLLER_H

#include "RememberStore.h"
#include "TickTickParse.h"
#include "TlsHttp.h"

#include <QList>
#include <QMap>
#include <QtCore/QFutureWatcher>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QSettings>
#include <QString>

// QML-facing controller: token setting, one-way TickTick -> Remember sync, log.
class SyncController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool hasToken READ hasToken NOTIFY tokenChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString log READ log NOTIFY logChanged)
    Q_PROPERTY(QString lastSync READ lastSync NOTIFY busyChanged)
public:
    explicit SyncController(QObject *parent = 0);

    bool hasToken() const;
    bool busy() const { return m_busy; }
    QString log() const { return m_log; }
    QString lastSync() const;

    Q_INVOKABLE void setToken(const QString &token);
    Q_INVOKABLE void clearToken();
    Q_INVOKABLE void syncNow();
    Q_INVOKABLE void copyLog();

signals:
    void tokenChanged();
    void busyChanged();
    void logChanged();

private slots:
    void onProjectsReply();
    void onProjectDataReply();
    void onTaskDetailReply();
    void onAutoSync();

private:
    void get(const QString &path, const char *slot);
    void fetchNextProject();
    void fetchNextDetail();
    void writeProject();
    void finish(bool ok);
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
    QList<TtTask> m_tasks;      // of m_current
    int m_detailIndex;          // next of m_tasks to ask for its tags
    int m_detailBudget;         // single-task requests left in this sync
    int m_tagged;               // items that came with tags
    int m_written;
    QMap<QString, int> m_kinds; // TickTick kind -> count, for the log
    int m_errors;
    QTimer m_autoTimer;
};

#endif
