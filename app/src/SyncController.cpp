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
static const int kMaxDeletes = 3;
// Raised when the write test covers more, so that write-back has to pass it again.
static const int kWriteTest = 4;

// Runs on a worker thread. BB10's own TLS stack (Qt 4 + system OpenSSL) fails the
// handshake with api.ticktick.com, so the bundled Mbed TLS is used instead.
static TlsHttpResult runRequest(const char *method, const QString &path, const QByteArray &token, const QByteArray &json)
{
    std::vector<std::string> headers;
    headers.push_back("Authorization: Bearer " + std::string(token.constData(), token.size()));
    headers.push_back("Accept: application/json");
    headers.push_back("User-Agent: SyncBerry/0.3.0 (BlackBerry 10)");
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

static QList<TtWriteResult> runChanges(const QList<TtChange> &list, bool canDelete, const QByteArray &token)
{
    HttpTransport http;
    http.token = token;
    QList<TtWriteResult> out;
    bool damaged = false;
    for (int i = 0; i < list.size(); ++i) {
        TtWriteResult r;
        if (damaged && list.at(i).isEdit())
            r.message = QString::fromUtf8("a szerkesztés leállt az előző hiba miatt");
        else if (list.at(i).remove && !canDelete)
            r.message = QString::fromUtf8("a törlés nem ment át az írási próbán");
        else
            r = ttWriteChange(&http, list.at(i));
        damaged = damaged || r.damaged;
        out << r;
    }
    return out;
}

typedef QPair<int, QString> TaskFate; // TtFate and its detail

static QList<TaskFate> runFates(const QStringList &tasks, const QStringList &learned,
                                const QStringList &closedProjects, const QByteArray &token)
{
    HttpTransport http;
    http.token = token;
    QList<TaskFate> out;
    for (int i = 0; i < tasks.size(); ++i) {
        TaskFate f;
        f.first = ttTaskFate(&http, tasks.at(i).section('|', 1), tasks.at(i).section('|', 0, 0),
                             learned, closedProjects, &f.second);
        out << f;
    }
    return out;
}

// Many deletions at once may mean lost data instead of the user's wish.
static bool tooManyDeletes(int deletes, int known)
{
    return deletes > kMaxDeletes || (deletes > 1 && deletes * 2 >= known);
}

struct SelfTestResult {
    QStringList log;
    QStringList works;
};

static SelfTestResult runSelfTest(const QByteArray &token)
{
    HttpTransport http;
    http.token = token;
    SelfTestResult r;
    r.works = ttWriteSelfTest(&http, &r.log);
    return r;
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
      m_heldDeletes(0),
      m_pending(0),
      m_approved(0)
{
    m_store.setWritable(writable());
    if (!m_tlsReady)
        append(QString::fromUtf8("Hiba: a TLS könyvtár nem indult el."));
    else if (!QFile::exists(QString::fromLatin1(kCaFile)))
        append(QString::fromUtf8("Hiba: hiányzik a tanúsítványfájl."));

    append("SyncBerry 0.3.0");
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
    return writable().contains("complete");
}

QStringList SyncController::writable() const
{
    return m_settings.value("writeTest").toInt() == kWriteTest ? m_settings.value("writable").toStringList()
                                                                : QStringList();
}

void SyncController::setWritable(const QStringList &works)
{
    m_settings.setValue("writable", works);
    m_settings.setValue("writeTest", kWriteTest);
    m_store.setWritable(works);
    emit writeBackChanged();
}

void SyncController::enableWriteBack()
{
    if (m_busy || !hasToken() || writeBack())
        return;
    m_busy = true;
    emit busyChanged();
    append(QString::fromUtf8("Írási próba eldobható TickTick-feladatokkal..."));
    QFutureWatcher<SelfTestResult> *w = new QFutureWatcher<SelfTestResult>(this);
    connect(w, SIGNAL(finished()), this, SLOT(onSelfTestDone()));
    w->setFuture(QtConcurrent::run(runSelfTest, m_settings.value("token").toString().toLatin1()));
}

void SyncController::onSelfTestDone()
{
    QFutureWatcher<SelfTestResult> *w = static_cast<QFutureWatcher<SelfTestResult> *>(sender());
    w->deleteLater();
    const SelfTestResult r = w->result();
    for (int i = 0; i < r.log.size(); ++i)
        append(r.log.at(i));
    setWritable(r.works.contains("complete") ? r.works : QStringList());
    if (!writeBack())
        append(QString::fromUtf8("A visszaírás kikapcsolva maradt."));
    else if (r.works.contains("edit"))
        append(QString::fromUtf8("Visszaírás bekapcsolva: a kipipálás, a szerkesztés%1 átmegy a TickTickbe.")
                   .arg(QString::fromUtf8(r.works.contains("create") ? " és az új feladat is" : " is")));
    else
        append(QString::fromUtf8("Visszaírás bekapcsolva, de csak a kipipálás megy át, a szerkesztés nem volt biztonságos."));
    m_busy = false;
    emit busyChanged();
}

void SyncController::disableWriteBack()
{
    if (writeBack())
        append(QString::fromUtf8("Visszaírás kikapcsolva."));
    m_pending = 0;
    setWritable(QStringList());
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
    const QString time = QDateTime::currentDateTime().toString("hh:mm:ss ");
    const QStringList lines = line.split('\n');
    for (int i = 0; i < lines.size(); ++i)
        m_log << time + lines.at(i);
    emit logChanged();
}

QString SyncController::log() const
{
    QStringList newestFirst;
    for (int i = m_log.size() - 1; i >= 0; --i)
        newestFirst << m_log.at(i);
    return newestFirst.join("\n");
}

void SyncController::copyLog()
{
    bb::system::Clipboard clipboard;
    clipboard.clear();
    clipboard.insert("text/plain", m_log.join("\n").toUtf8());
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
    if (!m_store.isReachable()) {
        append(QString::fromUtf8("A Remember most nem elérhető, ezért nem szinkronizálok."));
        return;
    }
    m_busy = true;
    emit busyChanged();
    m_closedProjects.clear();
    m_heldDeletes = 0;
    m_queue.clear();
    m_fetchedProjects.clear();
    m_seenTasks.clear();
    m_kinds.clear();
    m_changes = PhoneChanges();
    QString unlinked;
    m_store.unlinkReused(&unlinked);
    if (!unlinked.isEmpty())
        append(unlinked.trimmed());
    m_folders.clear();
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
        if (projects.at(i).closed) {
            m_closedProjects << projects.at(i).id;
            continue;
        }
        m_queue << projects.at(i);
        append(QString(" - %1 (%2)").arg(projects.at(i).name, projects.at(i).isNote ? "jegyzet" : "feladat"));
    }
    append(QString("%1 lista (+ Inbox).").arg(m_queue.size() - 1));
    fetchNextProject();
}

void SyncController::fetchNextProject()
{
    if (m_queue.isEmpty()) {
        QStringList kinds;
        for (QMap<QString, int>::const_iterator it = m_kinds.constBegin(); it != m_kinds.constEnd(); ++it)
            kinds << QString("%1: %2").arg(it.key()).arg(it.value());
        if (!kinds.isEmpty())
            append("TickTick típusok: " + kinds.join(", "));
        if (m_changes.deleted)
            append(QString::fromUtf8("%1 törölt bejegyzést nem hozok vissza, a TickTickben megmarad.").arg(m_changes.deleted));
        checkMissing();
        return;
    }
    m_current = m_queue.takeFirst();
    get("/project/" + QString::fromLatin1(QUrl::toPercentEncoding(m_current.id)) + "/data",
        SLOT(onProjectDataReply()));
}

void SyncController::checkMissing()
{
    m_missing = m_store.missingTasks(m_fetchedProjects, m_seenTasks, &m_changes);
    if (m_missing.isEmpty()) {
        collectNewAndSend();
        return;
    }
    QFutureWatcher<QList<TaskFate> > *w = new QFutureWatcher<QList<TaskFate> >(this);
    connect(w, SIGNAL(finished()), this, SLOT(onMissingChecked()));
    w->setFuture(QtConcurrent::run(runFates, m_missing, writable(), m_closedProjects,
                                   m_settings.value("token").toString().toLatin1()));
}

void SyncController::onMissingChecked()
{
    QFutureWatcher<QList<TaskFate> > *w = static_cast<QFutureWatcher<QList<TaskFate> > *>(sender());
    w->deleteLater();
    const QList<TaskFate> fates = w->result();
    int completed = 0, unknown = 0;
    QString detail, log;
    QStringList deleted;
    for (int i = 0; i < fates.size() && i < m_missing.size(); ++i) {
        const QString id = m_missing.at(i).section('|', 0, 0);
        if (fates.at(i).first == TtFateCompleted) {
            m_store.completeEntry(id);
            ++completed;
        } else if (fates.at(i).first == TtFateDeleted && !m_errors) { // it may have moved to a list that failed
            deleted << id;
        } else {
            ++unknown;
            detail = fates.at(i).second;
        }
    }
    const bool many = tooManyDeletes(deleted.size(), m_store.mappedCount());
    if (many && deleted.size() > m_approved) {
        m_heldDeletes = deleted.size();
        log += QString::fromUtf8("%1 feladatot töröltek a TickTickben. Ez sok egyszerre, ezért a telefonról "
                                 "csak a jóváhagyásod után törlöm.\n").arg(deleted.size());
    } else {
        if (many)
            m_approved -= deleted.size(); // the rest of the approval is for sendChanges()
        for (int i = 0; i < deleted.size(); ++i)
            m_store.deleteEntry(deleted.at(i), &log);
    }
    if (completed)
        log += QString::fromUtf8("%1 feladat kész lett a TickTickben, a telefonon is késznek jelöltem.\n").arg(completed);
    if (unknown)
        log += QString::fromUtf8("%1 feladat nincs a TickTick listáiban, de nem egyértelmű, mi lett vele (%2), "
                                 "a telefonon marad.\n").arg(unknown).arg(detail);
    if (!log.isEmpty())
        append(log.trimmed());
    collectNewAndSend();
}

void SyncController::collectNewAndSend()
{
    if (m_errors == 0 && writable().contains("create")) {
        QString log;
        for (QMap<QString, NotebookId>::const_iterator it = m_folders.constBegin(); it != m_folders.constEnd(); ++it)
            m_store.collectNew(it.key(), it.value(), &m_changes, &log);
        if (!log.isEmpty())
            append(log.trimmed());
    }
    sendChanges();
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
    if (!m_current.isNote)
        m_folders.insert(projectId, folder);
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

void SyncController::sendChanges()
{
    const int n = m_changes.toSend.size();
    int older = 0, asks = 0;
    QStringList deletes;
    for (int i = 0; i < n; ++i) {
        const TtChange &c = m_changes.toSend.at(i);
        older += c.older;
        asks += c.ask;
        if (c.remove)
            deletes << c.label;
    }
    const bool few = n <= kMaxUnapproved && !older && !asks && !tooManyDeletes(deletes.size(), m_store.mappedCount());
    const bool allowed = writeBack() && (few || n <= m_approved);
    m_pending = m_heldDeletes + (writeBack() && !allowed ? n : 0);
    emit writeBackChanged();
    if (!n || !allowed) {
        if (n && writeBack())
            append(QString::fromUtf8("%1 változás vár (ebből %2 régebbi új feladat, %3 törlés), csak a jóváhagyásod után küldöm el.")
                       .arg(n).arg(older).arg(deletes.size()));
        else if (n)
            append(QString::fromUtf8("%1 változás vár: a visszaírás ki van kapcsolva.").arg(n));
        if (!deletes.isEmpty())
            append(QString::fromUtf8("A telefonon törölted, a TickTickből törlésre vár: ") + deletes.join(", "));
        finish(m_errors == 0);
        return;
    }
    for (int i = 0; i < n; ++i)
        if (m_changes.toSend.at(i).isNew())
            m_store.aboutToCreate(m_changes.toSend.at(i));
    append(QString::fromUtf8("%1 változás küldése a TickTickbe...").arg(n));
    QFutureWatcher<QList<TtWriteResult> > *w = new QFutureWatcher<QList<TtWriteResult> >(this);
    connect(w, SIGNAL(finished()), this, SLOT(onChangesSent()));
    w->setFuture(QtConcurrent::run(runChanges, m_changes.toSend, writable().contains("delete"),
                                   m_settings.value("token").toString().toLatin1()));
}

static QString editedFields(const TtChange &c)
{
    QStringList f;
    if (c.setTitle)
        f << QString::fromUtf8("cím");
    if (c.setText)
        f << QString::fromUtf8("szöveg");
    if (c.setDue)
        f << QString::fromUtf8("határidő");
    if (c.setTags)
        f << QString::fromUtf8("címke");
    return f.join(", ");
}

void SyncController::onChangesSent()
{
    QFutureWatcher<QList<TtWriteResult> > *w = static_cast<QFutureWatcher<QList<TtWriteResult> > *>(sender());
    w->deleteLater();
    const QList<TtWriteResult> results = w->result();
    bool damaged = false;
    for (int i = 0; i < results.size() && i < m_changes.toSend.size(); ++i) {
        const TtChange &c = m_changes.toSend.at(i);
        const TtWriteResult &r = results.at(i);
        if (!r.createdId.isEmpty()) {
            m_store.created(c, r.createdId, r.fingerprint);
            append(QString::fromUtf8("Új feladat a TickTickben (szöveg: %1 karakter, címke: %2): %3")
                       .arg(c.text.size()).arg(c.tags.size()).arg(c.label));
        } else if (r.rejected && c.isNew()) {
            m_store.createRejected(c);
        } else if (r.rejected && c.remove && c.expected.isEmpty()) {
            m_store.forget(c.taskId); // open again in TickTick: the next sync brings it back
        }
        if (r.edited) {
            m_store.editSent(c, r.fingerprint);
            append(QString::fromUtf8("Átírva a TickTickben is (%1): %2").arg(editedFields(c), c.label));
        }
        if (r.removed) {
            m_store.forget(c.taskId);
            append(QString::fromUtf8("Törölve a TickTickből is: ") + c.label);
        }
        if (r.completed) {
            m_store.completionSent(c.taskId);
            append(QString::fromUtf8("Kész a TickTickben is: ") + c.label);
        }
        if (!r.message.isEmpty())
            append(QString::fromUtf8("Nem ment át (%1): %2").arg(r.message, c.label));
        damaged = damaged || r.damaged;
    }
    if (damaged) {
        QStringList works = writable();
        works.removeAll("edit");
        setWritable(works);
        append(QString::fromUtf8("A szerkesztés visszaírását biztonságból kikapcsoltam."));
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
