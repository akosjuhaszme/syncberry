// SPDX-License-Identifier: MIT
#include "BackgroundTimer.h"
#include "SyncController.h"
#include "Version.h"

#include <QDateTime>
#include <QTimer>
#include <bb/system/InvokeDateTime>
#include <bb/system/InvokeManager>
#include <bb/system/InvokeRecurrenceRule>
#include <bb/system/InvokeRecurrenceRuleFrequency>
#include <bb/system/InvokeReply>
#include <bb/system/InvokeReplyError>
#include <bb/system/InvokeRequest>
#include <bb/system/InvokeTargetReply>
#include <bb/system/InvokeTimerRequest>

using namespace bb::system;

static const char *kTimerId = "com.github.akosjuhaszme.syncberry.timer";
static const char *kTarget = "com.github.akosjuhaszme.syncberry.headless"; // see bar-descriptor.xml
static const int kShortest = 6; // minutes, the least the system accepts

BackgroundTimer::BackgroundTimer(QObject *parent)
    : QObject(parent), m_invoke(new InvokeManager(this)), m_running(false), m_attempt(0), m_again(false)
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

void BackgroundTimer::ensure()
{
    m_settings.sync();
    const QDateTime now = QDateTime::currentDateTime();
    const QDateTime woke = QDateTime::fromString(m_settings.value("lastWake").toString(), "yyyy.MM.dd hh:mm");
    const QDateTime registered = m_settings.value("timerRegistered").toDateTime();
    const QDateTime last = woke.isValid() && (!registered.isValid() || woke > registered) ? woke : registered;
    const int age = last.isValid() ? last.secsTo(now) : -1;
    if (minutes() > 0 && m_settings.value("timerVersion").toString() == SYNCBERRY_VERSION
            && age >= 0 && age < (minutes() + 5) * 60)
        return;
    apply();
}

void BackgroundTimer::tryNow()
{
    InvokeRequest request;
    request.setTarget(QString::fromLatin1(kTarget));
    request.setAction("bb.action.system.TIMER_FIRED");
    request.setMimeType("application/vnd.blackberry.system.event.TIMER_FIRED");
    InvokeTargetReply *reply = m_invoke->invoke(request);
    if (reply)
        connect(reply, SIGNAL(finished()), this, SLOT(onTried()));
    else
        emit message(QString::fromUtf8("A háttérprogram indítását nem sikerült elküldeni a rendszernek."));
}

void BackgroundTimer::onTried()
{
    InvokeTargetReply *reply = static_cast<InvokeTargetReply *>(sender());
    reply->deleteLater();
    if (reply->error() == InvokeReplyError::None)
        emit message(QString::fromUtf8("A rendszer elfogadta a háttérprogram indítását."));
    else
        emit message(QString::fromUtf8("A rendszer nem indította el a háttérprogramot (hiba %1).").arg(int(reply->error())));
}

void BackgroundTimer::apply()
{
    if (m_running) {
        m_again = true;
        return;
    }
    m_running = true;
    m_again = false;
    m_attempt = 0;
    m_refused.clear();
    // Fails harmlessly if there is no such timer yet.
    InvokeReply *reply = m_invoke->deregisterTimer(QString::fromLatin1(kTimerId));
    if (reply)
        connect(reply, SIGNAL(finished()), this, SLOT(onDeregistered()));
    else
        registerTimer();
}

void BackgroundTimer::onDeregistered()
{
    InvokeReply *reply = static_cast<InvokeReply *>(sender());
    reply->deleteLater();
    m_refused = reply->error() == InvokeReplyError::None ? "volt" : "nem volt";
    // A timer with the same id is refused, so let the old one go first.
    QTimer::singleShot(1000, this, SLOT(registerTimer()));
}

// Tries the wanted interval first, then every 6 minutes, which other BB10 apps
// use: SyncController::isDue() then skips the starts that come too early.
void BackgroundTimer::registerTimer()
{
    if (minutes() <= 0) {
        m_running = false;
        emit message(QString::fromUtf8("Háttérszinkron kikapcsolva."));
        if (m_again)
            apply();
        return;
    }
    // Counted from midnight, so that registering again does not start the waiting time over.
    InvokeRecurrenceRule rule(InvokeRecurrenceRuleFrequency::Minutely);
    if (m_attempt < 2)
        rule.setStartTime(InvokeDateTime(QDate::currentDate(), QTime(0, 0)));
    rule.setInterval(m_attempt == 0 ? minutes() : kShortest);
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
    if (reply->error() != InvokeReplyError::None) {
        m_refused += QString(", %1/%2").arg(int(reply->error())).arg(reply->errorCode());
        if (++m_attempt < 3 && !m_again) {
            QTimer::singleShot(1000, this, SLOT(registerTimer()));
            return;
        }
    }
    m_running = false;
    if (m_again) {
        apply();
        return;
    }
    if (reply->error() != InvokeReplyError::None) {
        emit message(QString::fromUtf8("A rendszer nem fogadta el a háttérszinkron időzítőjét (régi időzítő: %1).").arg(m_refused));
        return;
    }
    const int step = m_attempt == 0 ? minutes() : kShortest;
    m_settings.setValue("timerStep", step);
    m_settings.setValue("timerRegistered", QDateTime::currentDateTime());
    m_settings.setValue("timerVersion", SYNCBERRY_VERSION);
    m_settings.sync();
    emit message(QString::fromUtf8("Háttérszinkron beállítva: %1 percenként, bezárt app mellett is (%2. próba, régi időzítő: %3).")
                     .arg(minutes()).arg(m_attempt + 1).arg(m_refused));
}
