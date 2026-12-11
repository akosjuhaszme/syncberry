// SPDX-License-Identifier: MIT
#ifndef NOTEBOOKTESTER_H
#define NOTEBOOKTESTER_H

#include <QObject>
#include <QString>
#include <bb/pim/notebook/NotebookService>

// Spike: can a third-party app read/write the native Remember database?
class NotebookTester : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString log READ log NOTIFY logChanged)
public:
    explicit NotebookTester(QObject *parent = 0);
    QString log() const { return m_log; }

    Q_INVOKABLE void listNotebooks();
    Q_INVOKABLE void createTestData();
    Q_INVOKABLE void showRevision();
    Q_INVOKABLE void copyLog();

signals:
    void logChanged();

private slots:
    void onEntriesAdded(const QList<bb::pim::notebook::NotebookEntryId> &ids);
    void onEntriesUpdated(const QList<bb::pim::notebook::NotebookEntryId> &ids);
    void onEntriesDeleted(const QList<bb::pim::notebook::NotebookEntryId> &ids);
    void onEntriesChanged(bb::pim::notebook::SourceRevision revision);

private:
    void append(const QString &line);
    bb::pim::notebook::NotebookService *m_service;
    QString m_log;
};

#endif
