// SPDX-License-Identifier: MIT
#ifndef HEADLESSRUNNER_H
#define HEADLESSRUNNER_H

#include "SyncController.h"

#include <QDateTime>
#include <QObject>

// Runs one sync without any window, then quits.
class HeadlessRunner : public QObject
{
    Q_OBJECT
public:
    explicit HeadlessRunner(QObject *parent = 0);

private slots:
    void start();
    void onApprovalNeeded(int changes);
    void onSignInNeeded();
    void onDone();
    void onTick();

private:
    SyncController m_sync;
    QDateTime m_lastTick;
    int m_ran;    // seconds, without pauses
    int m_pauses;
};

#endif
