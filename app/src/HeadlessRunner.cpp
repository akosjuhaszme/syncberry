// SPDX-License-Identifier: MIT
#include "HeadlessRunner.h"

#include <QCoreApplication>
#include <QTimer>
#include <bb/platform/Notification>
#include <unistd.h>

HeadlessRunner::HeadlessRunner(QObject *parent)
    : QObject(parent), m_sync(SyncController::Background)
{
    connect(&m_sync, SIGNAL(approvalNeeded(int)), this, SLOT(onApprovalNeeded(int)));
    connect(&m_sync, SIGNAL(backgroundDone()), this, SLOT(onDone()));
    QTimer::singleShot(0, this, SLOT(start()));
    QTimer::singleShot(90 * 1000, this, SLOT(onTooLong()));
}

void HeadlessRunner::start()
{
    m_sync.syncInBackground();
}

void HeadlessRunner::onApprovalNeeded(int changes)
{
    bb::platform::Notification *n = new bb::platform::Notification(this);
    n->setTitle("SyncBerry");
    n->setBody(QString::fromUtf8("%1 változás a jóváhagyásodra vár. Nyisd meg a SyncBerryt.").arg(changes));
    n->notify();
}

void HeadlessRunner::onDone()
{
    QTimer::singleShot(500, QCoreApplication::instance(), SLOT(quit()));
}

// A connection attempt cannot be interrupted, so leave without waiting for it.
void HeadlessRunner::onTooLong()
{
    m_sync.abandon();
    _exit(1);
}
