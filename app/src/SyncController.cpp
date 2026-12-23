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
// Limits the extra requests per sync if /project/{id}/data leaves the tags out.
static const int kMaxDetailRequests = 100;
static const char *kCaFile = "app/native/assets/cacert.pem";

// Runs on a worker thread. BB10's own TLS stack (Qt 4 + system OpenSSL) fails the
// handshake with api.ticktick.com, so the bundled Mbed TLS is used instead.
static TlsHttpResult runGet(const QString &path, const QByteArray &token)
{
    std::vector<std::string> headers;
    headers.push_back("Authorization: Bearer " + std::string(token.constData(), token.size()));
    headers.push_back("Accept: application/json");
    headers.push_back("User-Agent: SyncBerry/0.1 (BlackBerry 10)");
    return tlsHttpGet(kApiHost, std::string((QString::fromLatin1(kApiBase) + path).toUtf8().constData()), headers, kCaFile, 30000);
}

SyncController::SyncController(QObject *parent)
    : QObject(parent),
      m_tlsReady(tlsHttpGlobalInit()),
      m_tlsLogged(false),
      m_service(new NotebookService(this)),
      m_store(m_service),
      m_busy(false),
      m_detailIndex(0),
      m_detailBudget(0),
      m_tagged(0),
      m_written(0),
      m_errors(0)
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
    append("Token törölve.");
    emit tokenChanged();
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
    m_detailBudget = kMaxDetailRequests;
    m_tagged = 0;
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
            append(QString("TickTick típusok: %1; címkés: %2 (címke forrása: %3)")
                       .arg(kinds.join(", ")).arg(m_tagged)
                       .arg(m_settings.value("dataHasTags").toBool() ? "lista" : "egyenként"));
        finish(m_errors == 0);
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
    m_tasks = ttParseProjectData(v);
    // The inbox's real id comes back in the data; map entries under it too.
    QString projectId = m_current.id;
    const QString realId = v.toMap().value("project").toMap().value("id").toString();
    if (!realId.isEmpty())
        projectId = realId;
    m_current.id = projectId;
    for (int i = 0; i < m_tasks.size(); ++i)
        if (m_tasks.at(i).hasTagsField)
            m_settings.setValue("dataHasTags", true);
    m_detailIndex = 0;
    fetchNextDetail();
}

// TickTick documents "tags" for a single task, but its example of the list reply
// has none. Until a list reply is seen with tags, ask for them task by task.
void SyncController::fetchNextDetail()
{
    if (m_detailIndex >= m_tasks.size() || m_detailBudget <= 0
            || m_settings.value("dataHasTags").toBool()) {
        writeProject();
        return;
    }
    --m_detailBudget;
    get("/project/" + QString::fromLatin1(QUrl::toPercentEncoding(m_current.id))
            + "/task/" + QString::fromLatin1(QUrl::toPercentEncoding(m_tasks.at(m_detailIndex).id)),
        SLOT(onTaskDetailReply()));
}

void SyncController::onTaskDetailReply()
{
    QByteArray body;
    if (checkReply(sender(), &body)) {
        bb::data::JsonDataAccess json;
        const TtTask detail = ttParseTask(json.loadFromBuffer(body));
        if (!json.hasError() && detail.id == m_tasks.at(m_detailIndex).id)
            m_tasks[m_detailIndex].tags = detail.tags;
    } else {
        append("A címkék lekérése nem sikerült, most címkék nélkül folytatom.");
        m_detailBudget = 0;
    }
    ++m_detailIndex;
    fetchNextDetail();
}

void SyncController::writeProject()
{
    const QList<TtTask> tasks = m_tasks;
    const QString projectId = m_current.id;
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
    int ok = 0, noteCount = 0, added = 0, moved = 0;
    for (int i = 0; i < tasks.size(); ++i) {
        TtTask t = tasks.at(i);
        if (t.projectId.isEmpty())
            t.projectId = projectId;
        ++m_kinds[t.kind.isEmpty() ? QString("nincs megadva") : t.kind];
        if (!t.tags.isEmpty())
            ++m_tagged;
        const bool isNote = m_current.isNote || t.isNote;
        if (isNote)
            ++noteCount;
        if (m_store.upsert(t, m_current, isNote ? notes : folder, &added, &moved, &log))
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
    if (added)
        line += QString(", új: %1").arg(added);
    if (moved)
        line += QString(", áthelyezve: %1").arg(moved);
    if (cleaned)
        line += QString(", törölt régi példány: %1").arg(cleaned);
    append(line);
    fetchNextProject();
}

void SyncController::finish(bool ok)
{
    if (ok) {
        m_settings.setValue("lastSync", QDateTime::currentDateTime().toString("yyyy.MM.dd hh:mm"));
        append(QString("Kész: %1 bejegyzés frissítve.").arg(m_written));
    } else {
        append(QString("Befejezve hibákkal (%1).").arg(m_errors));
    }
    m_busy = false;
    emit busyChanged();
}
