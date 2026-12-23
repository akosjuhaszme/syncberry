// SPDX-License-Identifier: MIT
#include "SyncController.h"

#include <QDateTime>
#include <QFile>
#include <QUrl>
#include <QtCore/QtConcurrentRun>
#include <bb/data/JsonDataAccess>
#include <bb/system/Clipboard>

using namespace bb::pim::notebook;

static const char *kApiHost = "api.ticktick.com";
static const char *kApiBase = "/open/v1";
static const char *kCaFile = "app/native/assets/cacert.pem";

static const int kMaxUnapproved = 5;

// Runs on a worker thread. BB10's own TLS stack (Qt 4 + system OpenSSL) fails the
// handshake with api.ticktick.com, so the bundled Mbed TLS is used instead.
static TlsHttpResult runRequest(const char *method, const QString &path, const QByteArray &token, const QByteArray &json)
{
    std::vector<std::string> headers;
    headers.push_back("Authorization: Bearer " + std::string(token.constData(), token.size()));
    headers.push_back("Accept: application/json");
    headers.push_back("User-Agent: SyncBerry/0.2 (BlackBerry 10)");
    return tlsHttpRequest(method, kApiHost, std::string((QString::fromLatin1(kApiBase) + path).toUtf8().constData()),
                          headers, std::string(json.constData(), json.size()), kCaFile, 30000);
}

static TlsHttpResult runGet(const QString &path, const QByteArray &token)
{
    return runRequest("GET", path, token, QByteArray());
}

struct HttpTransport : public TtTransport {
    QByteArray token;
    virtual int request(const char *method, const QString &path, const QByteArray &json,
                        QByteArray *reply, QString *error)
    {
        const TlsHttpResult r = runRequest(method, path, token, json);
        *reply = QByteArray(r.body.data(), int(r.body.size()));
        *error = QString::fromUtf8(r.error.c_str());
        return r.error.empty() ? r.status : 0;
    }
};

// One message per completion, empty on success.
static QStringList runCompletions(const QList<TtCompletion> &list, const QByteArray &token)
{
    HttpTransport http;
    http.token = token;
    QStringList out;
    for (int i = 0; i < list.size(); ++i)
        out << ttComplete(&http, list.at(i));
    return out;
}

// The log, with "ok" as the last line on success.
static QStringList runSelfTest(const QByteArray &token)
{
    HttpTransport http;
    http.token = token;
    QStringList log;
    if (ttWriteSelfTest(&http, &log))
        log << "ok";
    return log;
}

SyncController::SyncController(QObject *parent)
    : QObject(parent),
      m_tlsReady(tlsHttpGlobalInit()),
      m_tlsLogged(false),
      m_service(new NotebookService(this)),
      m_store(m_service),
      m_busy(false),
      m_written(0),
      m_errors(0),
      m_pending(0),
      m_approved(0)
{
    if (!m_tlsReady)
        append(QString::fromUtf8("Hiba: a TLS könyvtár nem indult el."));
    else if (!QFile::exists(QString::fromLatin1(kCaFile)))
        append(QString::fromUtf8("Hiba: hiányzik a tanúsítványfájl."));

    append(hasToken() ? "Token beállítva. Nyomd meg a Szinkron gombot."
                      : "Add meg a TickTick API tokent (TickTick web: Beállítások > Fiók > API Token).");

    connect(&m_autoTimer, SIGNAL(timeout()), this, SLOT(onAutoSync()));
    m_autoTimer.start(30 * 60 * 1000);
    if (hasToken())
        QTimer::singleShot(3000, this, SLOT(onAutoSync()));
}

void SyncController::onAutoSync()
{
    if (!hasToken() || m_busy)
        return;
    append(QString::fromUtf8("Automatikus szinkron indul."));
    syncNow();
}

bool SyncController::hasToken() const
{
    return !m_settings.value("token").toString().isEmpty();
}

QString SyncController::lastSync() const
{
    return m_settings.value("lastSync").toString();
}

void SyncController::setToken(const QString &token)
{
    const QString t = token.trimmed();
    if (t.isEmpty())
        return;
    m_settings.setValue("token", t);
    m_settings.sync();
    append("Token elmentve.");
    emit tokenChanged();
}

void SyncController::clearToken()
{
    m_settings.remove("token");
    disableWriteBack(); // another account has to pass the write test again
    append("Token törölve.");
    emit tokenChanged();
}

bool SyncController::writeBack() const
{
    return m_settings.value("writeBack").toBool();
}

void SyncController::enableWriteBack()
{
    if (m_busy || !hasToken() || writeBack())
        return;
    m_busy = true;
    emit busyChanged();
    append(QString::fromUtf8("Írási próba egy eldobható TickTick-feladattal..."));
    QFutureWatcher<QStringList> *w = new QFutureWatcher<QStringList>(this);
    connect(w, SIGNAL(finished()), this, SLOT(onSelfTestDone()));
    w->setFuture(QtConcurrent::run(runSelfTest, m_settings.value("token").toString().toLatin1()));
}

void SyncController::onSelfTestDone()
{
    QFutureWatcher<QStringList> *w = static_cast<QFutureWatcher<QStringList> *>(sender());
    w->deleteLater();
    QStringList log = w->result();
    const bool good = !log.isEmpty() && log.last() == QLatin1String("ok");
    if (good)
        log.removeLast();
    for (int i = 0; i < log.size(); ++i)
        append(log.at(i));
    if (good)
        m_settings.setValue("writeBack", true);
    append(good ? QString::fromUtf8("Visszaírás bekapcsolva: a Rememberben kipipált feladat a TickTickben is kész lesz.")
                : QString::fromUtf8("A visszaírás kikapcsolva maradt."));
    m_busy = false;
    emit busyChanged();
    emit writeBackChanged();
}

void SyncController::disableWriteBack()
{
    if (writeBack())
        append(QString::fromUtf8("Visszaírás kikapcsolva."));
    m_settings.setValue("writeBack", false);
    m_pending = 0;
    emit writeBackChanged();
}

void SyncController::sendPending()
{
    if (m_busy || !m_pending)
        return;
    m_approved = m_pending;
    syncNow();
}

void SyncController::restoreDeleted()
{
    if (m_busy)
        return;
    append(QString::fromUtf8("%1 törölt bejegyzést hoz vissza a következő szinkron.").arg(m_store.restoreDeleted()));
}

void SyncController::tagProbe()
{
    QString log;
    m_store.tagProbe(&log);
    append(log.trimmed());
}

void SyncController::append(const QString &line)
{
    m_log += QDateTime::currentDateTime().toString("hh:mm:ss ") + line + "\n";
    emit logChanged();
}

void SyncController::copyLog()
{
    bb::system::Clipboard clipboard;
    clipboard.clear();
    clipboard.insert("text/plain", m_log.toUtf8());
    append("Napló a vágólapon.");
}

void SyncController::get(const QString &path, const char *slot)
{
    QFutureWatcher<TlsHttpResult> *w = new QFutureWatcher<TlsHttpResult>(this);
    connect(w, SIGNAL(finished()), this, slot);
    w->setFuture(QtConcurrent::run(runGet, path, m_settings.value("token").toString().toLatin1()));
}

bool SyncController::checkReply(QObject *watcher, QByteArray *body)
{
    QFutureWatcher<TlsHttpResult> *w = static_cast<QFutureWatcher<TlsHttpResult> *>(watcher);
    w->deleteLater();
    const TlsHttpResult r = w->result();
    *body = QByteArray(r.body.data(), int(r.body.size()));
    if (!r.tlsInfo.empty() && !m_tlsLogged) {
        append(QString::fromUtf8("Kapcsolat: ") + QString::fromUtf8(r.tlsInfo.c_str()));
        m_tlsLogged = true;
    }
    if (!r.error.empty() || r.status != 200) {
        append(QString("HTTP %1, hiba: %2").arg(r.status).arg(QString::fromUtf8(r.error.c_str())));
        if (!body->isEmpty())
            append(QString::fromUtf8("Válasz: ") + QString::fromUtf8(body->left(300)));
        if (r.status == 401)
            append(QString::fromUtf8("A token érvénytelen vagy lejárt: adj meg újat."));
        return false;
    }
    return true;
}

void SyncController::syncNow()
{
    if (m_busy)
        return;
    if (!hasToken()) {
        append("Előbb add meg a tokent.");
        return;
    }
    m_busy = true;
    emit busyChanged();
    m_queue.clear();
    m_fetchedProjects.clear();
    m_seenTasks.clear();
    m_kinds.clear();
    m_changes = PhoneChanges();
    m_written = 0;
    m_errors = 0;

    if (!m_settings.value("spikeCleaned").toBool()) {
        QString log;
        m_store.removeSpikeFolder(&log);
        m_settings.setValue("spikeCleaned", true);
        if (!log.isEmpty())
            append(log.trimmed());
    }

    m_tlsLogged = false;
    append("Listák lekérése...");
    get("/project", SLOT(onProjectsReply()));
}

void SyncController::onProjectsReply()
{
    QByteArray body;
    if (!checkReply(sender(), &body)) {
        finish(false);
        return;
    }
    bb::data::JsonDataAccess json;
    const QVariant v = json.loadFromBuffer(body);
    if (json.hasError()) {
        append("Hibás JSON a listáknál.");
        finish(false);
        return;
    }
    const QList<TtProject> projects = ttParseProjects(v);
    // The inbox is not in /project; it is reachable as /project/inbox/data.
    TtProject inbox;
    inbox.id = "inbox";
    inbox.name = "Inbox";
    inbox.isNote = false;
    inbox.closed = false;
    m_queue << inbox;
    for (int i = 0; i < projects.size(); ++i) {
        if (projects.at(i).closed)
            continue;
        m_queue << projects.at(i);
        append(QString(" - %1 (%2)").arg(projects.at(i).name, projects.at(i).isNote ? "jegyzet" : "feladat"));
    }
    append(QString("%1 lista (+ Inbox).").arg(m_queue.size() - 1));
    fetchNextProject();
}

void SyncController::fetchNextProject()
{
    if (m_queue.isEmpty()) {
        const int completed = m_store.completeMissing(m_fetchedProjects, m_seenTasks);
        if (completed)
            append(QString("%1 feladat kész/törölt lett TickTickben, Remember-ben késznek jelölve.").arg(completed));
        QStringList kinds;
        for (QMap<QString, int>::const_iterator it = m_kinds.constBegin(); it != m_kinds.constEnd(); ++it)
            kinds << QString("%1: %2").arg(it.key()).arg(it.value());
        if (!kinds.isEmpty())
            append("TickTick típusok: " + kinds.join(", "));
        if (m_changes.edited)
            append(QString::fromUtf8("%1 bejegyzést a telefonon átírtál: ezeket nem írtam felül, és még nem küldöm el.").arg(m_changes.edited));
        if (m_changes.deleted)
            append(QString::fromUtf8("%1 bejegyzést a telefonon töröltél: nem hozom vissza, a TickTickben megmarad.").arg(m_changes.deleted));
        sendCompletions();
        return;
    }
    m_current = m_queue.takeFirst();
    get("/project/" + QString::fromLatin1(QUrl::toPercentEncoding(m_current.id)) + "/data",
        SLOT(onProjectDataReply()));
}

void SyncController::onProjectDataReply()
{
    QByteArray body;
    if (!checkReply(sender(), &body)) {
        append("Kihagyva: " + m_current.name);
        ++m_errors;
        fetchNextProject();
        return;
    }
    bb::data::JsonDataAccess json;
    const QVariant v = json.loadFromBuffer(body);
    if (json.hasError()) {
        append("Hibás JSON: " + m_current.name);
        ++m_errors;
        fetchNextProject();
        return;
    }
    const QList<TtTask> tasks = ttParseProjectData(v);
    // The inbox's real id comes back in the data; map entries under it too.
    QString projectId = m_current.id;
    const QString realId = v.toMap().value("project").toMap().value("id").toString();
    if (!realId.isEmpty())
        projectId = realId;
    m_current.id = projectId;

    QString log;
    const NotebookId folder = m_store.folderFor(m_current, &log);
    if (!folder.isValid()) {
        append(log.trimmed());
        append("Nincs célmappa: " + m_current.name);
        ++m_errors;
        fetchNextProject();
        return;
    }
    const NotebookId notes = m_store.notesFolderId();
    int ok = 0, noteCount = 0;
    const int movedBefore = m_changes.moved;
    for (int i = 0; i < tasks.size(); ++i) {
        TtTask t = tasks.at(i);
        if (t.projectId.isEmpty())
            t.projectId = projectId;
        ++m_kinds[t.kind.isEmpty() ? QString("nincs megadva") : t.kind];
        const bool isNote = m_current.isNote || t.isNote;
        if (isNote)
            ++noteCount;
        if (m_store.upsert(t, m_current, isNote ? notes : folder, &m_changes, &log))
            ++ok;
        else
            ++m_errors;
        m_seenTasks.insert(t.id);
    }
    const int cleaned = m_store.cleanLeftovers(tasks, m_current, folder, &log);
    m_fetchedProjects.insert(projectId);
    m_written += ok;
    if (!log.isEmpty())
        append(log.trimmed());
    QString line = QString("%1: %2/%3 bejegyzés").arg(m_current.name).arg(ok).arg(tasks.size());
    if (noteCount)
        line += QString(", ebből %1 jegyzet").arg(noteCount);
    const int moved = m_changes.moved - movedBefore;
    if (moved)
        line += QString(", áthelyezve: %1").arg(moved);
    if (cleaned)
        line += QString(", törölt régi példány: %1").arg(cleaned);
    append(line);
    fetchNextProject();
}

void SyncController::sendCompletions()
{
    const int n = m_changes.completions.size();
    const bool allowed = writeBack() && (n <= kMaxUnapproved || n <= m_approved);
    m_pending = writeBack() && !allowed ? n : 0;
    emit writeBackChanged();
    if (!n || !allowed) {
        if (m_pending)
            append(QString::fromUtf8("%1 kipipált feladat vár: ez sok, ezért csak a jóváhagyásod után küldöm el.").arg(n));
        else if (n)
            append(QString::fromUtf8("%1 kipipált feladat vár: a visszaírás ki van kapcsolva.").arg(n));
        finish(m_errors == 0);
        return;
    }
    append(QString::fromUtf8("%1 kipipálás küldése a TickTickbe...").arg(n));
    QFutureWatcher<QStringList> *w = new QFutureWatcher<QStringList>(this);
    connect(w, SIGNAL(finished()), this, SLOT(onCompletionsSent()));
    w->setFuture(QtConcurrent::run(runCompletions, m_changes.completions, m_settings.value("token").toString().toLatin1()));
}

void SyncController::onCompletionsSent()
{
    QFutureWatcher<QStringList> *w = static_cast<QFutureWatcher<QStringList> *>(sender());
    w->deleteLater();
    const QStringList messages = w->result();
    for (int i = 0; i < messages.size() && i < m_changes.completions.size(); ++i) {
        const TtCompletion &c = m_changes.completions.at(i);
        if (messages.at(i).isEmpty()) {
            m_store.completionSent(c.taskId);
            append(QString::fromUtf8("Kész a TickTickben is: ") + c.title);
        } else {
            append(QString::fromUtf8("Nem küldtem el (%1): %2").arg(messages.at(i), c.title));
        }
    }
    finish(m_errors == 0);
}

void SyncController::finish(bool ok)
{
    m_approved = 0;
    if (ok) {
        m_settings.setValue("lastSync", QDateTime::currentDateTime().toString("yyyy.MM.dd hh:mm"));
        append(QString("Kész: %1 bejegyzés ellenőrizve.").arg(m_written));
    } else {
        append(QString("Befejezve hibákkal (%1).").arg(m_errors));
    }
    m_busy = false;
    emit busyChanged();
}
