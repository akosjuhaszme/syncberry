// SPDX-License-Identifier: MIT
#include "BackgroundTimer.h"
#include "SyncController.h"

#include <bb/system/InvokeManager>
#include <bb/system/InvokeRecurrenceRule>
#include <bb/system/InvokeRecurrenceRuleFrequency>
#include <bb/system/InvokeReply>
#include <bb/system/InvokeReplyError>
#include <bb/system/InvokeTimerRequest>

using namespace bb::system;

static const char *kTimerId = "com.github.akosjuhaszme.syncberry.timer";
static const char *kTarget = "com.github.akosjuhaszme.syncberry.headless"; // see bar-descriptor.xml

BackgroundTimer::BackgroundTimer(QObject *parent)
    : QObject(parent), m_invoke(new InvokeManager(this)), m_running(false), m_again(false)
{
}

int BackgroundTimer::minutes() const
{
    return SyncController::interval(m_settings);
}

void BackgroundTimer::next()
{
    const int now = minutes();
    m_settings.setValue("interval", now == 30 ? 60 : now == 60 ? 0 : now == 0 ? 15 : 30);
    m_settings.sync();
    emit minutesChanged();
    apply();
}

void BackgroundTimer::apply()
{
    if (m_running) {
        m_again = true;
        return;
    }
    m_running = true;
    m_again = false;
    // Fails harmlessly if there is no such timer yet.
    InvokeReply *reply = m_invoke->deregisterTimer(QString::fromLatin1(kTimerId));
    if (reply)
        connect(reply, SIGNAL(finished()), this, SLOT(onDeregistered()));
    else
        registerTimer();
}

void BackgroundTimer::onDeregistered()
{
    sender()->deleteLater();
    registerTimer();
}

void BackgroundTimer::registerTimer()
{
    if (minutes() <= 0) {
        m_running = false;
        emit message(QString::fromUtf8("Háttérszinkron kikapcsolva."));
        if (m_again)
            apply();
        return;
    }
    InvokeRecurrenceRule rule(InvokeRecurrenceRuleFrequency::Minutely);
    rule.setInterval(minutes());
    InvokeReply *reply = m_invoke->registerTimer(
        InvokeTimerRequest(QString::fromLatin1(kTimerId), rule, QString::fromLatin1(kTarget)));
    if (reply) {
        connect(reply, SIGNAL(finished()), this, SLOT(onRegistered()));
    } else {
        m_running = false;
        emit message(QString::fromUtf8("A háttérszinkron időzítőjét nem sikerült elküldeni a rendszernek."));
    }
}

void BackgroundTimer::onRegistered()
{
    InvokeReply *reply = static_cast<InvokeReply *>(sender());
    reply->deleteLater();
    m_running = false;
    if (m_again) {
        apply();
        return;
    }
    if (reply->error() == InvokeReplyError::None)
        emit message(QString::fromUtf8("Háttérszinkron beállítva: %1 percenként, bezárt app mellett is.").arg(minutes()));
    else
        emit message(QString::fromUtf8("A rendszer nem fogadta el a háttérszinkron időzítőjét (hiba %1).").arg(int(reply->error())));
}
