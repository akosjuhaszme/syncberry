// SPDX-License-Identifier: MIT
#ifndef BACKGROUNDTIMER_H
#define BACKGROUNDTIMER_H

#include <QObject>
#include <QSettings>
#include <QString>

namespace bb { namespace system { class InvokeManager; } }

// Asks the system to start the background program (headless.cpp) at regular
// intervals, also while the app is closed.
class BackgroundTimer : public QObject
{
    Q_OBJECT
    // Minutes between two background syncs, 0 if turned off.
    Q_PROPERTY(int minutes READ minutes NOTIFY minutesChanged)
public:
    explicit BackgroundTimer(QObject *parent = 0);
    int minutes() const;
    // Steps through 30, 60, 0 and 15 minutes.
    Q_INVOKABLE void next();
    // Starts the background program right away: tells a program that cannot
    // start from a timer that does not fire.
    Q_INVOKABLE void tryNow();

public slots:
    // Registers the timer unless it is known to work or was registered just now;
    // registering starts the waiting time over.
    void ensure();
    void apply();

signals:
    void minutesChanged();
    void message(const QString &line);

private slots:
    void onDeregistered();
    void onRegistered();
    void onTried();

private:
    void registerTimer();

    bb::system::InvokeManager *m_invoke;
    QSettings m_settings;
    bool m_running;
    bool m_again; // the interval was changed while a request was running
};

#endif
