// SPDX-License-Identifier: MIT
#ifndef KEYSHARING_H
#define KEYSHARING_H

#include <QByteArray>
#include <QObject>
#include <bb/system/InvokeRequest>
#include <bb/system/SystemUiResult>

namespace bb { namespace system { class InvokeManager; class SystemDialog; } }
class SyncController;

// Gives the Notion key to DayBerry, each time only after the user agreed.
class KeySharing : public QObject
{
    Q_OBJECT
public:
    explicit KeySharing(SyncController *sync, QObject *parent = 0);

signals:
    void message(const QString &line);

private slots:
    void onInvoked(const bb::system::InvokeRequest &request);
    void onAnswered(bb::system::SystemUiResult::Type result);
    void onSent();

private:
    void reply(const QByteArray &answer, const QByteArray &key = QByteArray());

    SyncController *m_sync;
    bb::system::InvokeManager *m_invoke;
    bb::system::SystemDialog *m_dialog;
    QByteArray m_nonce;
};

#endif
