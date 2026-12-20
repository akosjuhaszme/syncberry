// SPDX-License-Identifier: MIT
#ifndef SYNCCONTROLLER_H
#define SYNCCONTROLLER_H

#include "RememberStore.h"
#include "TickTickParse.h"

#include <QList>
#include <QtNetwork/QSslError>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QSettings>
#include <QString>

class QNetworkAccessManager;
class QNetworkReply;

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
    void onAutoSync();
    void onSslErrors(QNetworkReply *reply, const QList<QSslError> &errors);

private:
    QNetworkReply *get(const QString &path);
    void fetchNextProject();
    void finish(bool ok);
    void append(const QString &line);
    bool checkReply(QNetworkReply *reply, QByteArray *body);

    QNetworkAccessManager *m_net;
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
    int m_errors;
    QTimer m_autoTimer;
};

#endif
