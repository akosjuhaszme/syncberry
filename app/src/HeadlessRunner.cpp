// SPDX-License-Identifier: MIT
#include "HeadlessRunner.h"

#include <QCoreApplication>
#include <QTimer>
#include <bb/platform/Notification>
#include <unistd.h>

static const int kTick = 2;     // seconds
static const int kLimit = 90;   // seconds of running time for one sync
static const int kPause = 30;   // a longer gap between two ticks means that the phone stopped the program
static const int kMaxPauses = 5;

HeadlessRunner::HeadlessRunner(QObject *parent)
    : QObject(parent), m_sync(SyncController::Background), m_lastTick(QDateTime::currentDateTime()), m_ran(0), m_pauses(0)
{
    connect(&m_sync, SIGNAL(approvalNeeded(int)), this, SLOT(onApprovalNeeded(int)));
    connect(&m_sync, SIGNAL(signInNeeded()), this, SLOT(onSignInNeeded()));
    connect(&m_sync, SIGNAL(backgroundDone()), this, SLOT(onDone()));
    QTimer::singleShot(0, this, SLOT(start()));
    QTimer *tick = new QTimer(this);
    connect(tick, SIGNAL(timeout()), this, SLOT(onTick()));
    tick->start(kTick * 1000);
}

void HeadlessRunner::start()
{
    m_sync.syncInBackground();
}

void HeadlessRunner::onApprovalNeeded(int changes)
{
    bb::platform::Notification *n = new bb::platform::Notification(this);
    n->setTitle("SyncBerry");
    n->setBody(QString::fromUtf8("%1 changes are waiting for your approval. Open SyncBerry.").arg(changes));
    n->notify();
}

void HeadlessRunner::onSignInNeeded()
{
    bb::platform::Notification *n = new bb::platform::Notification(this);
    n->setTitle("SyncBerry");
    n->setBody("Apple ended the iCloud session. Open SyncBerry and sign in again.");
    n->notify();
}

void HeadlessRunner::onDone()
{
    QTimer::singleShot(500, QCoreApplication::instance(), SLOT(quit()));
}

// While the phone sleeps it may stop this program in the middle of a sync, until
// the next start of the timer, which then only wakes this process again.
void HeadlessRunner::onTick()
{
    const QDateTime now = QDateTime::currentDateTime();
    const int gap = m_lastTick.secsTo(now);
    m_lastTick = now;
    if (gap > kPause && ++m_pauses <= kMaxPauses) {
        m_sync.resumed(m_ran, gap);
        m_ran = 0;
        return;
    }
    m_ran += kTick;
    if (m_ran < kLimit)
        return;
    // A connection attempt cannot be interrupted, so leave without waiting for it.
    m_sync.abandon();
    _exit(1);
}
