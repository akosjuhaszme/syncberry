// SPDX-License-Identifier: MIT
#ifndef HEADLESSRUNNER_H
#define HEADLESSRUNNER_H

#include "SyncController.h"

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
    void onDone();
    void onTooLong();

private:
    SyncController m_sync;
};

#endif
