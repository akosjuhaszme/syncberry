// SPDX-License-Identifier: MIT
#include "SyncController.h"
#include "RememberExport.h"
#include "MemoryLimit.h"
#include "SyncLock.h"
#include "Version.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QUrl>
#include <QtCore/QtConcurrentRun>
#include <bb/data/JsonDataAccess>
#include <bb/system/Clipboard>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace bb::pim::notebook;

static const char *kApiHost = "api.ticktick.com";
static const char *kApiBase = "/open/v1";
static const char *kCaFile = "app/native/assets/cacert.pem";
static const int kLogLines = 200;
static const unsigned kRetryDelay = 2; // seconds

// The background program has 90 seconds for everything.
static const int kNotionBudget = 5 * 60 * 1000;
static const int kNotionBackgroundBudget = 30 * 1000;
static const int kIcloudBudget = 5 * 60 * 1000;
static const int kIcloudBackgroundBudget = 35 * 1000;

static const int kMaxUnapproved = 5;
static const int kMaxDeletes = 3;
// Raised when the write test covers more, so that write-back has to pass it again.
static const int kWriteTest = 4;

static QByteArray dataFile(const char *name)
{
    return QFile::encodeName(QDir::homePath() + "/" + QLatin1String(name));
}

// The background program may be started in another working directory.
static QByteArray caFile()
{
    if (QFile::exists(QString::fromLatin1(kCaFile)))
        return kCaFile;
    return QFile::encodeName(QCoreApplication::applicationDirPath() + "/assets/cacert.pem");
}

// Runs on a worker thread. BB10's own TLS stack (Qt 4 + system OpenSSL) fails the
// handshake with api.ticktick.com, so the bundled Mbed TLS is used instead.
static TlsHttpResult runRequest(const char *method, const QString &path, const QByteArray &token, const QByteArray &json)
{
    std::vector<std::string> headers;
    headers.push_back("Authorization: Bearer " + std::string(token.constData(), token.size()));
    headers.push_back("Accept: application/json");
    headers.push_back("User-Agent: SyncBerry/" SYNCBERRY_VERSION " (BlackBerry 10)");
    const std::string url((QString::fromLatin1(kApiBase) + path).toUtf8().constData());
    const std::string body(json.constData(), json.size());
    const std::string ca(caFile().constData());
    TlsHttpResult r = tlsHttpRequest(method, kApiHost, url, headers, body, ca, 30000);
    // TickTick sometimes answers 500 for a moment. Only reading is safe to repeat.
    if (r.error.empty() && r.status >= 500 && r.status <= 599 && qstrcmp(method, "GET") == 0) {
        sleep(kRetryDelay);
        r = tlsHttpRequest(method, kApiHost, url, headers, body, ca, 30000);
    }
    return r;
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
            r.message = QString::fromUtf8("editing stopped because of the previous error");
        else if (list.at(i).remove && !canDelete)
            r.message = QString::fromUtf8("deleting did not pass the write test");
        else
            r = ttWriteChange(&http, list.at(i));
        damaged = damaged || r.damaged;
        out << r;
    }
    return out;
}

typedef QPair<int, QString> TaskFate; // TtFate and its detail

static QList<TaskFate> runFates(const QStringList &tasks, const QStringList &learned,
                                const QStringList &fetchedProjects, const QStringList &closedProjects,
                                const QByteArray &token)
{
    HttpTransport http;
    http.token = token;
    QList<TaskFate> out;
    for (int i = 0; i < tasks.size(); ++i) {
        TaskFate f;
        f.first = ttTaskFate(&http, tasks.at(i).section('|', 1), tasks.at(i).section('|', 0, 0),
                             learned, fetchedProjects, closedProjects, &f.second);
        out << f;
    }
    return out;
}

// The iCloud session is a file of its own that only the app's user can read.
static QVariantMap loadIcloud()
{
    QFile file(QFile::decodeName(dataFile("icloud.json")));
    if (!file.open(QIODevice::ReadOnly))
        return QVariantMap();
    bb::data::JsonDataAccess json;
    const QVariant v = json.loadFromBuffer(file.readAll());
    return json.hasError() ? QVariantMap() : v.toMap();
}

static bool saveIcloud(const QVariantMap &state)
{
    const QByteArray name = dataFile("icloud.json"), part = name + ".new";
    QFile::remove(QFile::decodeName(part));
    const mode_t before = umask(077);
    QFile file(QFile::decodeName(part));
    const QByteArray json = ttToJson(state);
    const bool ok = file.open(QIODevice::WriteOnly) && file.write(json) == json.size() && file.flush();
    file.close();
    umask(before);
    return ok && ::rename(part.constData(), name.constData()) == 0;
}

struct AppleTransport : public IcTransport {
    std::string ca;
    int timeout;
    virtual TlsHttpResult request(const char *method, const std::string &host, const std::string &path,
                                  const std::vector<std::string> &headers, const std::string &body)
    {
        return tlsHttpRequest(method, host, path, headers, body, ca, timeout);
    }
};

static IcResult runIcloud(const IcJob &job, const QByteArray &ca)
{
    AppleTransport http;
    http.ca = std::string(ca.constData(), ca.size());
    http.timeout = 30000;
    return IcClient(&http, job.state).fetch(job);
}

enum IcStep { IcSignIn, IcSms, IcCode };

struct IcSignInJob {
    int step;
    QVariantMap state;
    QString account, password, code;
    QByteArray ca;
};

struct IcSignInResult {
    int outcome;
    QVariantMap state;
    QString error;
};

static IcSignInResult runIcloudSignIn(const IcSignInJob &job)
{
    AppleTransport http;
    http.ca = std::string(job.ca.constData(), job.ca.size());
    http.timeout = 30000;
    IcClient client(&http, job.state);
    IcSignInResult r;
    r.outcome = job.step == IcSignIn ? client.signIn(job.account, job.password)
              : job.step == IcSms ? client.sendSms() : client.submitCode(job.code, job.password);
    r.state = client.state();
    r.error = client.error();
    tlsHttpClose();
    return r;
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

SyncController::SyncController(Mode mode, QObject *parent)
    : QObject(parent),
      m_mode(mode),
      m_tlsReady(tlsHttpGlobalInit()),
      m_tlsLogged(false),
      m_service(new NotebookService(this)),
      m_store(m_service),
      m_notion(m_service),
      m_icloud(m_service),
      m_tickTickOk(true),
      m_othersOk(true),
      m_busy(false),
      m_written(0),
      m_errors(0),
      m_decided(false),
      m_paused(false),
      m_pending(0),
      m_pendingNotion(0),
      m_pendingBefore(0),
      m_approvedNotion(0),
      m_approved(0)
{
    m_store.setWritable(writable());
    loadLog();
    if (!m_tlsReady)
        append(QString::fromUtf8("Error: the TLS library did not start."));
    else if (!QFile::exists(QFile::decodeName(caFile())))
        append(QString::fromUtf8("Error: the certificate file is missing."));

    if (m_mode == Background)
        return;
    m_pending = m_settings.value("pending").toInt();
    m_pendingNotion = m_settings.value("pendingNotion").toInt();
    append("SyncBerry " SYNCBERRY_VERSION);
    if (hasToken())
        append("TickTick token is set.");
    else if (!connected())
        append("Enter your TickTick API token (TickTick web: Settings > Account > API Token), or connect Notion or iCloud.");

    connect(&m_autoTimer, SIGNAL(timeout()), this, SLOT(onAutoSync()));
    m_autoTimer.start(5 * 60 * 1000);
    if (hasNotion())
        append("Notion token is set.");
    if (icloud() == "ended")
        append("iCloud: sign in again.");
    else if (hasIcloud())
        append("iCloud is connected.");
    if (connected())
        QTimer::singleShot(3000, this, SLOT(syncNow()));
}

int SyncController::interval(const QSettings &settings)
{
    return settings.value("interval", 30).toInt();
}

// The app and the background program share the interval, so that together they
// do not sync more often than the user wants.
bool SyncController::isDue() const
{
    const int minutes = interval(m_settings);
    if (minutes <= 0)
        return false;
    // The timer may start the background program more often than wanted.
    const int step = m_settings.value("timerStep", minutes).toInt();
    const int age = m_settings.value("lastRun").toDateTime().secsTo(QDateTime::currentDateTime());
    return !m_settings.contains("lastRun") || age < 0 || age >= (step < minutes ? minutes - 3 : minutes / 2) * 60;
}

void SyncController::onAutoSync()
{
    if (m_busy)
        return;
    m_settings.sync(); // the background program may have synced since
    const int age = m_settings.value("lastRun").toDateTime().secsTo(QDateTime::currentDateTime());
    if (!connected() || !isDue() || (age >= 0 && age < interval(m_settings) * 60))
        return;
    append(QString::fromUtf8("Automatic sync starting."));
    syncNow();
}

void SyncController::syncInBackground()
{
    m_settings.sync();
    // First of all, so that a crash later on cannot look like a missing start.
    m_settings.setValue("lastWake", QDateTime::currentDateTime().toString("yyyy.MM.dd hh:mm"));
    m_settings.sync();
    const bool connected = this->connected();
    if (!connected)
        append(QString::fromUtf8("Background program started, but there is no account to sync."));
    else if (!isDue() && m_settings.value("timerStep", interval(m_settings)).toInt() >= interval(m_settings))
        append(QString::fromUtf8("Background program started and skipped the sync, there was one recently."));
    if (connected && isDue()) {
        append(QString::fromUtf8("Background program started (%1).").arg(memoryLimitText()));
        syncNow();
    }
    if (!m_busy)
        emit backgroundDone();
}

void SyncController::abandon()
{
    const int seconds = m_busy ? m_startedAt.secsTo(QDateTime::currentDateTime()) : 0;
    QString line = "The background sync took too long and was stopped";
    if (m_busy)
        line += " at: " + m_step;
    line += ".";
    if (seconds > 180)
        line += QString(" The phone had paused it, %1 minutes passed.").arg(seconds / 60);
    append(line);
    // Not the current time, so that the next start of the timer is not skipped.
    m_settings.setValue("lastRun", m_busy ? m_startedAt : QDateTime::currentDateTime());
    m_settings.sync();
    if (m_busy && syncLockRefresh(dataFile("sync.lock").constData()))
        QFile::remove(QFile::decodeName(dataFile("running")));
    unlock();
}

// Notes what the sync is doing, so that the next one can tell where this one ended.
// False if this process was paused, so that what it has loaded may be out of date.
bool SyncController::step(const QString &name)
{
    if (!syncLockRefresh(dataFile("sync.lock").constData()) || m_paused)
        return false;
    m_step = name;
    QFile file(QFile::decodeName(dataFile("running")));
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        file.write((m_startedAt.toString("hh:mm:ss") + "|" + name).toUtf8());
    return true;
}

void SyncController::resumed(int ranFor, int pausedFor)
{
    if (!m_busy)
        return;
    append(QString("The phone paused this sync after %1 s for %2 minutes at: %3.")
               .arg(ranFor).arg(pausedFor / 60).arg(m_step));
    m_paused = true;
}

void SyncController::startAgain()
{
    syncNow();
    if (!m_busy)
        emit backgroundDone();
}

bool SyncController::notionWaits() const
{
    return hasNotion() && choicePending("notion");
}

QString SyncController::waitingFor() const
{
    QStringList names;
    if (hasToken() && choicePending("ticktick"))
        names << "TickTick";
    if (notionWaits())
        names << "Notion";
    if (hasIcloud() && choicePending("icloud"))
        names << "iCloud";
    return names.join(", ");
}

static QStringList asLists(const QMap<QString, QString> &names)
{
    QStringList out;
    for (QMap<QString, QString>::const_iterator it = names.constBegin(); it != names.constEnd(); ++it)
        out << it.key() + "|" + it.value();
    return out;
}

static bool byName(const QString &a, const QString &b)
{
    return QString::localeAwareCompare(a.section('|', 1).toLower(), b.section('|', 1).toLower()) < 0;
}

// Names the lists that are new but stay out, so that nobody waits for them in vain.
void SyncController::updateLists(const QString &kind, QStringList lists)
{
    const SyncChoice choice = SyncChoice::load(kind);
    const QStringList before = knownLists(kind);
    QSet<QString> ids;
    for (int i = 0; i < before.size(); ++i)
        ids.insert(before.at(i).section('|', 0, 0));
    QStringList fresh;
    for (int i = 0; i < lists.size() && !before.isEmpty(); ++i)
        if (!ids.contains(lists.at(i).section('|', 0, 0)) && !choice.allows(lists.at(i).section('|', 0, 0)))
            fresh << lists.at(i).section('|', 1);
    if (!fresh.isEmpty())
        append("New, but not synced until you choose it: " + fresh.join(", "));
    qSort(lists.begin(), lists.end(), byName);
    setKnownLists(kind, lists);
}

QVariantList SyncController::choices() const
{
    static const char *const kinds[][2] = { { "ticktick", "TickTick lists" }, { "notion", "Notion pages, with their subpages" },
                                            { "icloud", "Apple Reminders lists" }, { "icnotes", "Apple Notes folders" } };
    const bool connected[] = { hasToken(), hasNotion(), hasIcloud(), hasIcloud() && icloudNotes() };
    QVariantList out;
    for (int k = 0; k < 4; ++k) {
        const QStringList lists = knownLists(kinds[k][0]);
        if (!connected[k] || lists.isEmpty())
            continue;
        const SyncChoice choice = SyncChoice::load(kinds[k][0]);
        QVariantList items;
        for (int i = 0; i < lists.size(); ++i) {
            QVariantMap item;
            item.insert("id", lists.at(i).section('|', 0, 0));
            item.insert("name", lists.at(i).section('|', 1));
            item.insert("on", choice.allows(lists.at(i).section('|', 0, 0)));
            items << item;
        }
        QVariantMap section;
        section.insert("kind", QString(kinds[k][0]));
        section.insert("name", QString(kinds[k][1]));
        section.insert("automatic", choice.automatic);
        section.insert("items", items);
        out << section;
    }
    return out;
}

void SyncController::saveChoice(const QString &kind, bool automatic, const QString &chosen)
{
    SyncChoice choice;
    choice.automatic = automatic;
    choice.on = chosen.split('\n', QString::SkipEmptyParts).toSet();
    const QStringList lists = knownLists(kind);
    for (int i = 0; i < lists.size(); ++i) {
        const QString id = lists.at(i).section('|', 0, 0);
        if (!choice.on.contains(id))
            choice.off.insert(id);
    }
    choice.save(kind);
    m_settings.sync();
    append(QString("Chosen to sync, %1: %2 of %3, new ones %4.").arg(kind == "ticktick" ? "TickTick" : kind == "notion" ? "Notion"
               : kind == "icloud" ? "Apple Reminders" : "Apple Notes").arg(choice.on.size()).arg(lists.size())
               .arg(automatic ? "too" : "not"));
    emit tokenChanged();
}

struct ListsJob {
    QByteArray tickTick, ca;
    NotionJob notion; // no token: not connected
    IcJob icloud;     // no state: not connected
};

struct ListsResult {
    QStringList tickTick, problems;
    NotionResult notion;
    IcResult icloud;
};

static ListsResult runLists(const ListsJob &job)
{
    ListsResult out;
    if (!job.tickTick.isEmpty()) {
        const TlsHttpResult r = runGet("/project", job.tickTick);
        bb::data::JsonDataAccess json;
        const QVariant v = json.loadFromBuffer(QByteArray(r.body.data(), int(r.body.size())));
        if (!r.error.empty() || r.status != 200 || json.hasError() || v.type() == QVariant::Map) {
            out.problems << "TickTick: " + (r.error.empty() ? QString("HTTP %1").arg(r.status) : QString::fromUtf8(r.error.c_str()));
        } else {
            out.tickTick << "inbox|Inbox";
            const QList<TtProject> projects = ttParseProjects(v);
            for (int i = 0; i < projects.size(); ++i)
                if (!projects.at(i).closed)
                    out.tickTick << projects.at(i).id + "|" + projects.at(i).name;
        }
    }
    if (!job.notion.token.isEmpty()) {
        out.notion = notionFetch(job.notion);
        if (!out.notion.error.isEmpty())
            out.problems << "Notion: " + out.notion.error;
        else if (out.notion.roots.isEmpty())
            out.problems << "Notion shows no pages to this token.";
    }
    if (!job.icloud.state.isEmpty()) {
        out.icloud = runIcloud(job.icloud, job.ca);
        if (!out.icloud.error.isEmpty())
            out.problems << "iCloud: " + out.icloud.error;
    }
    tlsHttpClose();
    return out;
}

void SyncController::loadLists()
{
    if (m_busy || !lock()) {
        m_listsMessage = "A sync is running, try again in a minute.";
        emit tokenChanged();
        return;
    }
    ListsJob job;
    job.ca = caFile();
    if (hasToken())
        job.tickTick = m_settings.value("token").toString().toLatin1();
    if (hasNotion())
        job.notion.token = m_settings.value("notionToken").toString().toLatin1();
    job.notion.caFile = job.ca;
    job.notion.budgetMs = kNotionBudget;
    job.notion.listOnly = job.notion.askOwner = true;
    if (hasIcloud())
        job.icloud.state = loadIcloud();
    job.icloud.notes = icloudNotes();
    job.icloud.listOnly = true;
    job.icloud.budgetMs = kIcloudBudget;
    m_listsMessage.clear();
    m_busy = true;
    emit busyChanged();
    emit tokenChanged();
    QFutureWatcher<ListsResult> *w = new QFutureWatcher<ListsResult>(this);
    connect(w, SIGNAL(finished()), this, SLOT(onListsLoaded()));
    w->setFuture(QtConcurrent::run(runLists, job));
}

void SyncController::onListsLoaded()
{
    QFutureWatcher<ListsResult> *w = static_cast<QFutureWatcher<ListsResult> *>(sender());
    w->deleteLater();
    const ListsResult r = w->result();
    m_settings.sync();
    if (!r.tickTick.isEmpty())
        updateLists("ticktick", r.tickTick);
    if (!r.notion.roots.isEmpty())
        updateLists("notion", r.notion.roots);
    if (!r.notion.owner.isEmpty())
        m_settings.setValue("notionOwner", r.notion.owner);
    if (!r.icloud.lists.isEmpty())
        updateLists("icloud", asLists(r.icloud.lists));
    if (!r.icloud.folders.isEmpty())
        updateLists("icnotes", asLists(r.icloud.folders));
    if (!r.icloud.state.isEmpty() && hasIcloud())
        saveIcloud(r.icloud.state); // Apple renews the cookies
    m_settings.sync();
    unlock();
    m_listsMessage = r.problems.join("\n");
    if (!m_listsMessage.isEmpty())
        append(m_listsMessage);
    m_busy = false;
    emit busyChanged();
    emit tokenChanged();
}

void SyncController::overtaken()
{
    tlsHttpClose();
    // The start of the timer that ended the pause went to this process, so do its sync now.
    const bool again = m_paused && syncLockRefresh(dataFile("sync.lock").constData());
    m_paused = false;
    if (again) {
        append("Starting the sync again.");
        m_settings.setValue("lastWake", QDateTime::currentDateTime().toString("yyyy.MM.dd hh:mm"));
        QFile::remove(QFile::decodeName(dataFile("running"))); // already in the log
        unlock();
        m_busy = false;
        QTimer::singleShot(3000, this, SLOT(startAgain())); // the phone may still be connecting
        return;
    }
    append("The phone had paused this sync, and another one has run since.");
    m_approved = m_approvedNotion = 0;
    m_settings.sync();
    m_busy = false;
    refresh();
    if (m_mode == Background)
        emit backgroundDone();
}

bool SyncController::lock()
{
    return syncLockAcquire(dataFile("sync.lock").constData());
}

void SyncController::unlock()
{
    syncLockRelease(dataFile("sync.lock").constData());
}

void SyncController::refresh()
{
    m_settings.sync();
    loadLog();
    if (!m_busy) {
        m_pending = m_settings.value("pending").toInt();
        m_pendingNotion = m_settings.value("pendingNotion").toInt();
    }
    emit logChanged();
    emit busyChanged();
    emit writeBackChanged();
    emit tokenChanged();
}

QString SyncController::lastWake() const
{
    return m_settings.value("lastWake").toString();
}

QString SyncController::lastBackground() const
{
    return m_settings.value("lastBackground").toString();
}

QString SyncController::pendingList() const
{
    return (m_settings.value("pendingList").toStringList() + m_settings.value("pendingNotionList").toStringList()).join("\n");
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
    askForChoice("ticktick");
    m_settings.sync();
    append("TickTick token saved.");
    emit tokenChanged();
}

void SyncController::clearToken()
{
    m_settings.remove("token");
    disableWriteBack();
    m_settings.remove("writeTest"); // another account has to pass the write test again
    append("TickTick token removed.");
    emit tokenChanged();
}

bool SyncController::hasNotion() const
{
    return !m_settings.value("notionToken").toString().isEmpty();
}

void SyncController::setNotionToken(const QString &token)
{
    const QString t = token.trimmed();
    if (t.isEmpty())
        return;
    m_settings.setValue("notionToken", t);
    askForChoice("notion");
    m_settings.remove("notionOwner");
    m_settings.sync();
    append("Notion token saved.");
    emit tokenChanged();
}

QStringList SyncController::notionPages() const
{
    QStringList titles;
    const QStringList pages = m_settings.value("notionPages").toStringList();
    for (int i = 0; i < pages.size(); ++i)
        titles << pages.at(i).section('|', 1) + (pages.at(i).startsWith("s:") ? " (database)" : "");
    return titles;
}

QString SyncController::notionPlace() const
{
    return m_settings.value("notionPlace", m_settings.value("notionParent")).toString().section('|', 1);
}

int SyncController::notionPlaceIndex() const
{
    const QString place = m_settings.value("notionPlace").toString().section('|', 0, 0);
    const QStringList pages = m_settings.value("notionPages").toStringList();
    for (int i = 0; i < pages.size() && !place.isEmpty(); ++i)
        if (pages.at(i).section('|', 0, 0) == place)
            return i;
    return -1;
}

bool SyncController::notionAskPlace() const
{
    return hasNotion() && m_settings.value("notionAskPlace").toBool();
}

bool SyncController::notionNeedsParent() const
{
    return hasNotion() && m_settings.value("notionNeedsParent").toBool();
}

QByteArray SyncController::notionToken() const
{
    return m_settings.value("notionToken").toString().toLatin1();
}

bool SyncController::notionShared() const
{
    return hasNotion() && m_settings.value("notionOwner").toString() == "workspace";
}

void SyncController::setNotionParent(int index)
{
    const QStringList pages = m_settings.value("notionPages").toStringList();
    if (index < 0 || index >= pages.size())
        return;
    m_settings.setValue("notionParent", pages.at(index));
    m_settings.setValue("notionPlace", pages.at(index));
    m_settings.setValue("notionNeedsParent", false);
    m_settings.setValue("notionAskPlace", false);
    m_settings.beginGroup("notionNew"); // what the old place refused may be fine there
    const QStringList notes = m_settings.childKeys();
    for (int i = 0; i < notes.size(); ++i) {
        QVariantMap state = m_settings.value(notes.at(i)).toMap();
        if (state.remove("refused"))
            m_settings.setValue(notes.at(i), state);
    }
    m_settings.endGroup();
    m_settings.sync();
    append("Notion: new notes go to \"" + notionPlace() + "\".");
    emit tokenChanged();
}

void SyncController::clearNotionToken()
{
    m_settings.remove("notionToken");
    m_settings.remove("notionParent"); // another account has other pages
    m_settings.remove("notionPages");
    m_settings.remove("notionPlace");
    m_settings.remove("notionAskPlace");
    m_settings.remove("notionOwner");
    m_settings.remove("notionNeedsParent");
    m_pendingNotion = 0;
    m_settings.setValue("pendingNotion", 0);
    m_settings.remove("pendingNotionList");
    emit writeBackChanged();
    m_settings.sync();
    append("Notion token removed. The notes stay on the phone.");
    emit tokenChanged();
}

QString SyncController::icloud() const
{
    if (!m_icloudSignIn.isEmpty())
        return "code";
    return m_settings.value("icloud").toString();
}

QString SyncController::icloudAccount() const
{
    return m_settings.value("icloudAccount").toString();
}

bool SyncController::icloudNotes() const
{
    return m_settings.value("icloudNotes", true).toBool();
}

void SyncController::setIcloudNotes(bool on)
{
    m_settings.setValue("icloudNotes", on);
    m_settings.sync();
    append(on ? "iCloud: notes are synced too." : "iCloud: only reminders are synced. The notes stay on the phone.");
    emit tokenChanged();
}

void SyncController::icloudSignIn(const QString &account, const QString &password)
{
    if (m_busy || account.trimmed().isEmpty() || password.isEmpty())
        return;
    m_settings.setValue("icloudAccount", account.trimmed().toLower());
    m_icloudPassword = password;
    m_icloudSignIn = QVariantMap();
    startIcloudSignIn(IcSignIn, QString());
}

void SyncController::icloudSubmitCode(const QString &code)
{
    QString digits = code;
    digits.remove(' ');
    if (m_busy || m_icloudSignIn.isEmpty())
        return;
    if (digits.isEmpty()) {
        m_icloudMessage = "Type the six-digit code into the field first.";
        emit tokenChanged();
        return;
    }
    startIcloudSignIn(IcCode, digits);
}

void SyncController::icloudSendSms()
{
    if (!m_busy && !m_icloudSignIn.isEmpty())
        startIcloudSignIn(IcSms, QString());
}

void SyncController::startIcloudSignIn(int step, const QString &code)
{
    if (!lock()) {
        m_icloudMessage = "A background sync is running, try again in a minute.";
        emit tokenChanged();
        return;
    }
    IcSignInJob job;
    job.step = step;
    job.state = step == IcSignIn ? loadIcloud() : m_icloudSignIn;
    job.account = icloudAccount();
    job.password = m_icloudPassword;
    job.code = code;
    job.ca = caFile();
    m_icloudMessage = "Talking to Apple...";
    m_busy = true;
    emit busyChanged();
    emit tokenChanged();
    QFutureWatcher<IcSignInResult> *w = new QFutureWatcher<IcSignInResult>(this);
    connect(w, SIGNAL(finished()), this, SLOT(onIcloudSignIn()));
    w->setFuture(QtConcurrent::run(runIcloudSignIn, job));
}

void SyncController::endIcloudSignIn()
{
    m_icloudPassword.fill('x');
    m_icloudPassword.clear();
    m_icloudSignIn.clear();
}

void SyncController::onIcloudSignIn()
{
    QFutureWatcher<IcSignInResult> *w = static_cast<QFutureWatcher<IcSignInResult> *>(sender());
    w->deleteLater();
    const IcSignInResult r = w->result();
    m_icloudMessage = r.error;
    bool signedIn = false;
    if (r.outcome == IcClient::Ok) {
        endIcloudSignIn();
        signedIn = saveIcloud(r.state);
        m_icloudMessage = signedIn ? QString() : QString("The session could not be saved on the phone.");
        if (signedIn)
            m_settings.setValue("icloud", "ok");
        if (signedIn)
            askForChoice("icloud");
        append(signedIn ? "iCloud: signed in." : "iCloud: " + m_icloudMessage);
    } else if (r.outcome == IcClient::NeedCode) {
        m_icloudSignIn = r.state;
        if (r.error.isEmpty()) {
            // "phone" is set once Apple has sent a text message; then only that code counts.
            const bool texted = !r.state.value("phone").toMap().isEmpty();
            m_icloudMessage = texted ? "Apple sent a text message. Enter the code from it; a code shown on a device does not work now."
                                     : "Apple accepted the password and asked your devices. Waiting for the code.";
        }
        append("iCloud: " + m_icloudMessage);
    } else {
        if (!m_icloudSignIn.isEmpty())
            m_icloudSignIn = r.state; // a wrong code can be corrected
        else
            endIcloudSignIn();
        append("iCloud: " + r.error);
    }
    m_settings.sync();
    unlock();
    m_busy = false;
    emit busyChanged();
    emit tokenChanged();
    if (signedIn)
        syncNow();
}

void SyncController::icloudSignOut()
{
    if (m_busy)
        return;
    endIcloudSignIn();
    m_icloudMessage.clear();
    if (icloud().isEmpty()) { // only a sign-in was cancelled
        append("iCloud: sign-in cancelled.");
        emit tokenChanged();
        return;
    }
    QFile::remove(QFile::decodeName(dataFile("icloud.json")));
    m_settings.remove("icloud");
    m_settings.sync();
    append("iCloud: signed out. The reminders and notes stay on the phone.");
    emit tokenChanged();
}

bool SyncController::writeBack() const
{
    return writable().contains("complete");
}

QStringList SyncController::writable() const
{
    if (m_settings.value("writeOff").toBool() || m_settings.value("writeTest").toInt() != kWriteTest)
        return QStringList();
    return m_settings.value("writable").toStringList();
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
    m_settings.remove("writeOff");
    if (writeBack() && writable().contains("edit")) {
        m_settings.sync();
        m_store.setWritable(writable());
        append(QString::fromUtf8("Sending changes is on."));
        emit writeBackChanged();
        return;
    }
    if (!lock()) { // a sync now would copy the throwaway tasks to the phone
        m_settings.setValue("writeOff", true);
        append(QString::fromUtf8("A background sync is running, try again in a minute."));
        return;
    }
    m_busy = true;
    emit busyChanged();
    append(QString::fromUtf8("Write test with throwaway TickTick tasks..."));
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
        append(QString::fromUtf8("Sending changes stays off."));
    else if (r.works.contains("edit"))
        append(QString::fromUtf8("Sending changes is on: completed%1 and edited tasks go to TickTick.")
                   .arg(QString::fromUtf8(r.works.contains("create") ? ", new" : "")));
    else
        append(QString::fromUtf8("Sending changes is on, but only for completed tasks: editing was not safe."));
    tlsHttpClose();
    m_settings.sync();
    unlock();
    m_busy = false;
    emit busyChanged();
}

void SyncController::disableWriteBack()
{
    if (writeBack())
        append(QString::fromUtf8("Sending changes is off."));
    m_pending = 0;
    m_settings.setValue("pending", 0);
    m_settings.remove("pendingList");
    m_settings.setValue("writeOff", true); // keeps what the write test found
    m_settings.sync();
    m_store.setWritable(QStringList());
    emit writeBackChanged();
}

void SyncController::sendPending()
{
    if (m_busy || !pending())
        return;
    m_approved = m_pending;
    m_approvedNotion = m_pendingNotion;
    syncNow();
}

void SyncController::saveRemember()
{
    if (m_busy)
        return;
    const QDateTime now = QDateTime::currentDateTime();
    int entries = 0, attachments = 0;
    const QByteArray text = rememberExport(m_service, now, &entries, &attachments);
    if (text.isEmpty()) {
        append("Backup: nothing found in Remember.");
        return;
    }
    const QString dir = "/accounts/1000/shared/documents/SyncBerry backup";
    const QString name = now.toString("'remember-'yyyyMMdd-hhmmss'.txt'");
    QFile file(dir + "/" + name + ".part");
    if (!QDir().mkpath(dir) || !file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        append("Error: no access to Documents. Allow Shared Files for SyncBerry in Settings > Security and Privacy > Application Permissions.");
        return;
    }
    const bool written = file.write(text) == text.size() && file.flush();
    file.close();
    if (!written || !file.rename(dir + "/" + name)) {
        file.remove();
        append("Error: the backup could not be written. Is the storage full?");
        return;
    }
    append(QString("Backup saved: %1 tasks and notes, Documents/SyncBerry backup/%2").arg(entries).arg(name)
           + (attachments > 0 ? QString(" (%1 attachments not included)").arg(attachments) : QString()));
}

void SyncController::restoreDeleted()
{
    if (m_busy)
        return;
    append(QString::fromUtf8("The next sync brings back %1 deleted entries.").arg(m_store.restoreDeleted() + m_notion.restoreDeleted() + m_icloud.restoreDeleted()));
}

void SyncController::append(const QString &line)
{
    const QString time = QDateTime::currentDateTime().toString("MM.dd hh:mm:ss ");
    const QStringList lines = line.split('\n');
    QByteArray added;
    for (int i = 0; i < lines.size(); ++i) {
        m_log << time + lines.at(i);
        added += m_log.last().toUtf8() + '\n';
    }
    QFile file(QFile::decodeName(dataFile("log.txt")));
    if (file.open(QIODevice::WriteOnly | QIODevice::Append))
        file.write(added);
    emit logChanged();
}

void SyncController::routine(const QString &line)
{
    if (m_mode == Foreground)
        append(line);
}

// The log is a file because the background program writes it too.
void SyncController::loadLog()
{
    QFile file(QFile::decodeName(dataFile("log.txt")));
    if (!file.open(QIODevice::ReadOnly))
        return;
    QStringList lines = QString::fromUtf8(file.readAll()).split('\n', QString::SkipEmptyParts);
    file.close();
    const bool tooLong = lines.size() > 5 * kLogLines;
    while (lines.size() > kLogLines)
        lines.removeFirst();
    m_log = lines;
    if (tooLong && file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        file.write((lines.join("\n") + "\n").toUtf8());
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
    append("Log copied to the clipboard.");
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
        routine(QString::fromUtf8("Connection: ") + QString::fromUtf8(r.tlsInfo.c_str()));
        m_tlsLogged = true;
    }
    if (!r.error.empty() || r.status != 200) {
        append(QString("HTTP %1, error: %2").arg(r.status).arg(QString::fromUtf8(r.error.c_str())));
        if (!body->isEmpty())
            append(QString::fromUtf8("Answer: ") + QString::fromUtf8(body->left(300)));
        if (r.status == 401)
            append(QString::fromUtf8("The token is invalid or has expired: enter a new one."));
        return false;
    }
    return true;
}

void SyncController::syncNow()
{
    if (m_busy)
        return;
    if (!connected()) {
        append("Connect TickTick, Notion or iCloud first.");
        return;
    }
    if (mustChoose() && m_mode != Background)
        append(waitingFor() + " is not synced yet: tap Choose what to sync first.");
    if (!m_store.isReachable()) {
        append(QString::fromUtf8("Remember is not available now, so there was no sync."));
        return;
    }
    if (!lock()) {
        append(QString::fromUtf8(m_mode == Background ? "The app is syncing, so the background program skipped it."
                                                      : "A background sync is running, try again in a minute."));
        m_approved = m_approvedNotion = 0;
        return;
    }
    m_busy = true;
    emit busyChanged();
    m_started.start();
    m_startedAt = QDateTime::currentDateTime();
    QFile previous(QFile::decodeName(dataFile("running")));
    if (previous.open(QIODevice::ReadOnly)) {
        const QString left = QString::fromUtf8(previous.readAll());
        previous.close();
        if (left.contains('|'))
            append(QString("The previous sync (started %1) did not finish, it stopped at: %2.")
                       .arg(left.section('|', 0, 0), left.section('|', 1)));
    }
    step("reading Remember");
    m_settings.sync(); // the other program may have changed something
    m_pendingBefore = m_settings.value("pending").toInt() + m_settings.value("pendingNotion").toInt();
    m_store.setWritable(writable());
    m_closedProjects.clear();
    m_knownProjects.clear();
    m_heldDeletes.clear();
    m_waiting.clear();
    m_decided = false;
    m_queue.clear();
    m_fetchedProjects.clear();
    m_seenTasks.clear();
    m_kinds.clear();
    m_changes = PhoneChanges();
    QString unlinked;
    m_store.unlinkReused(&unlinked);
    m_notion.checkPhone(&unlinked);
    m_icloud.checkPhone(&unlinked);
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
    if (!hasToken() || choicePending("ticktick")) {
        finish(true);
        return;
    }
    routine("Loading lists...");
    step("loading the TickTick lists");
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
    if (json.hasError() || v.type() == QVariant::Map) { // an error message instead of the lists
        append("Invalid JSON in the lists.");
        finish(false);
        return;
    }
    if (!step("reading the TickTick lists")) {
        overtaken();
        return;
    }
    const QList<TtProject> projects = ttParseProjects(v);
    for (int i = 0; i < projects.size(); ++i)
        m_knownProjects.insert(projects.at(i).id);
    // The inbox is not in /project; it is reachable as /project/inbox/data.
    TtProject inbox;
    inbox.id = "inbox";
    inbox.name = "Inbox";
    inbox.isNote = false;
    inbox.closed = false;
    const SyncChoice choice = SyncChoice::load("ticktick");
    QStringList names("inbox|Inbox");
    if (choice.allows(inbox.id))
        m_queue << inbox;
    for (int i = 0; i < projects.size(); ++i) {
        if (projects.at(i).closed) {
            m_closedProjects << projects.at(i).id;
            continue;
        }
        names << projects.at(i).id + "|" + projects.at(i).name;
        if (!choice.allows(projects.at(i).id)) {
            m_closedProjects << projects.at(i).id; // a task may have been moved there
            continue;
        }
        m_queue << projects.at(i);
        routine(QString(" - %1 (%2)").arg(projects.at(i).name, projects.at(i).isNote ? "notes" : "tasks"));
    }
    routine(QString("%1 lists of %2.").arg(m_queue.size()).arg(names.size()));
    updateLists("ticktick", names);
    if (m_settings.contains("choiceDrop/ticktick")) {
        QString log;
        m_store.leaveOut(choice, &log);
        m_settings.remove("choiceDrop/ticktick");
        if (!log.isEmpty())
            append(log.trimmed());
    }
    fetchNextProject();
}

void SyncController::fetchNextProject()
{
    if (m_queue.isEmpty()) {
        QStringList kinds;
        for (QMap<QString, int>::const_iterator it = m_kinds.constBegin(); it != m_kinds.constEnd(); ++it)
            kinds << QString("%1: %2").arg(it.key()).arg(it.value());
        if (!kinds.isEmpty())
            routine("TickTick types: " + kinds.join(", "));
        if (m_changes.deleted)
            append(QString::fromUtf8("%1 entries deleted on the phone stay in TickTick.").arg(m_changes.deleted));
        checkMissing();
        return;
    }
    m_current = m_queue.takeFirst();
    if (!step("loading " + m_current.name)) {
        overtaken();
        return;
    }
    get("/project/" + QString::fromLatin1(QUrl::toPercentEncoding(m_current.id)) + "/data",
        SLOT(onProjectDataReply()));
}

void SyncController::checkMissing()
{
    // Whether a list is gone is only certain if nothing went wrong.
    m_goneLists.clear();
    m_missing = m_store.missingTasks(m_fetchedProjects, m_seenTasks, &m_changes, m_knownProjects,
                                     m_errors ? 0 : &m_goneLists);
    if (!step("checking completed and deleted tasks")) {
        overtaken();
        return;
    }
    if (m_missing.isEmpty()) {
        collectNewAndSend();
        return;
    }
    QFutureWatcher<QList<TaskFate> > *w = new QFutureWatcher<QList<TaskFate> >(this);
    connect(w, SIGNAL(finished()), this, SLOT(onMissingChecked()));
    w->setFuture(QtConcurrent::run(runFates, m_missing, writable(), QStringList(m_fetchedProjects.toList()), m_closedProjects,
                                   m_settings.value("token").toString().toLatin1()));
}

void SyncController::onMissingChecked()
{
    QFutureWatcher<QList<TaskFate> > *w = static_cast<QFutureWatcher<QList<TaskFate> > *>(sender());
    w->deleteLater();
    const QList<TaskFate> fates = w->result();
    if (!step("applying completed and deleted tasks")) {
        overtaken();
        return;
    }
    int completed = 0;
    bool listGone = false;
    QString log;
    QStringList deleted;
    for (int i = 0; i < fates.size() && i < m_missing.size(); ++i) {
        const QString id = m_missing.at(i).section('|', 0, 0);
        if (fates.at(i).first == TtFateCompleted) {
            m_store.completeEntry(id);
            ++completed;
        } else if (fates.at(i).first == TtFateDeleted && !m_errors) { // it may have moved to a list that failed
            deleted << id;
            listGone = listGone || m_goneLists.contains(m_missing.at(i).section('|', 1));
        } else {
            log += QString("Not in the TickTick lists, stays on the phone (%1): %2\n")
                       .arg(fates.at(i).second, m_store.titleOf(id));
        }
    }
    const bool many = listGone || tooManyDeletes(deleted.size(), m_store.mappedCount());
    if (many && deleted.size() > m_approved) {
        m_heldDeletes = deleted;
        log += QString::fromUtf8("%1 entries were deleted in TickTick. They are deleted from the phone "
                                 "only after you approve it, the app shows which ones.\n").arg(deleted.size());
    } else {
        if (many)
            m_approved -= deleted.size(); // the rest of the approval is for sendChanges()
        for (int i = 0; i < deleted.size(); ++i)
            m_store.deleteEntry(deleted.at(i), &log);
    }
    if (completed)
        log += QString::fromUtf8("%1 tasks completed in TickTick, marked completed on the phone too.\n").arg(completed);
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
    if (!step("writing " + m_current.name)) {
        sender()->deleteLater();
        overtaken();
        return;
    }
    QByteArray body;
    if (!checkReply(sender(), &body)) {
        append("Skipped: " + m_current.name);
        ++m_errors;
        fetchNextProject();
        return;
    }
    bb::data::JsonDataAccess json;
    const QVariant v = json.loadFromBuffer(body);
    if (json.hasError()) {
        append("Invalid JSON: " + m_current.name);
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
        append("No folder: " + m_current.name);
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
        ++m_kinds[t.kind.isEmpty() ? QString("not given") : t.kind];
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
    QString line = QString("%1: %2/%3 entries").arg(m_current.name).arg(ok).arg(tasks.size());
    if (noteCount)
        line += QString(", %1 of them notes").arg(noteCount);
    const int moved = m_changes.moved - movedBefore;
    if (moved)
        line += QString(", moved: %1").arg(moved);
    if (cleaned)
        line += QString(", old copies deleted: %1").arg(cleaned);
    if (moved || cleaned || ok < tasks.size())
        append(line);
    else
        routine(line);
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
    m_pending = m_heldDeletes.size() + (writeBack() && !allowed ? n : 0);
    m_decided = true;
    for (int i = 0; i < n && writeBack() && !allowed; ++i) {
        const TtChange &c = m_changes.toSend.at(i);
        m_waiting << QString(c.isNew() ? "New in TickTick: %1" : c.remove ? "Delete in TickTick: %1"
                             : c.isEdit() ? "Change in TickTick: %1" : "Complete in TickTick: %1").arg(c.label);
    }
    m_settings.setValue("pending", m_pending);
    emit writeBackChanged();
    if (!n || !allowed) {
        if (n && writeBack())
            append(QString::fromUtf8("%1 changes are waiting for your approval (%2 older new tasks, %3 deletions).")
                       .arg(n).arg(older).arg(deletes.size()));
        else if (n)
            append(QString::fromUtf8("%1 changes are waiting: sending changes is off.").arg(n));
        if (!deletes.isEmpty())
            append(QString::fromUtf8("Deleted on the phone, waiting to be deleted in TickTick: ") + deletes.join(", "));
        finish(m_errors == 0);
        return;
    }
    for (int i = 0; i < n; ++i)
        if (m_changes.toSend.at(i).isNew())
            m_store.aboutToCreate(m_changes.toSend.at(i));
    m_settings.sync(); // must not get lost if the system stops us while sending
    append(QString::fromUtf8("Sending %1 changes to TickTick...").arg(n));
    step("sending changes to TickTick");
    QFutureWatcher<QList<TtWriteResult> > *w = new QFutureWatcher<QList<TtWriteResult> >(this);
    connect(w, SIGNAL(finished()), this, SLOT(onChangesSent()));
    w->setFuture(QtConcurrent::run(runChanges, m_changes.toSend, writable().contains("delete"),
                                   m_settings.value("token").toString().toLatin1()));
}

static QString editedFields(const TtChange &c)
{
    QStringList f;
    if (c.setTitle)
        f << QString::fromUtf8("title");
    if (c.setText)
        f << QString::fromUtf8("text");
    if (c.setDue)
        f << QString::fromUtf8("due date");
    if (c.setTags)
        f << QString::fromUtf8("tags");
    return f.join(", ");
}

void SyncController::onChangesSent()
{
    QFutureWatcher<QList<TtWriteResult> > *w = static_cast<QFutureWatcher<QList<TtWriteResult> > *>(sender());
    w->deleteLater();
    const QList<TtWriteResult> results = w->result();
    m_settings.sync();
    const bool alone = step("applying what TickTick answered");
    bool damaged = false;
    for (int i = 0; i < results.size() && i < m_changes.toSend.size(); ++i) {
        const TtChange &c = m_changes.toSend.at(i);
        const TtWriteResult &r = results.at(i);
        if (!r.createdId.isEmpty()) {
            m_store.created(c, r.createdId, r.fingerprint);
            append(QString::fromUtf8("New task in TickTick (text: %1 characters, tags: %2): %3")
                       .arg(c.text.size()).arg(c.tags.size()).arg(c.label));
        } else if (r.rejected && c.isNew()) {
            m_store.createRejected(c);
        } else if (r.rejected && c.remove && c.expected.isEmpty()) {
            m_store.forget(c.taskId); // open again in TickTick: the next sync brings it back
        }
        if (r.edited) {
            m_store.editSent(c, r.fingerprint);
            append(QString::fromUtf8("Changed in TickTick too (%1): %2").arg(editedFields(c), c.label));
        }
        if (r.removed) {
            m_store.forget(c.taskId);
            append(QString::fromUtf8("Deleted in TickTick too: ") + c.label);
        }
        if (r.completed) {
            m_store.completionSent(c.taskId);
            append(QString::fromUtf8("Completed in TickTick too: ") + c.label);
        }
        if (!r.message.isEmpty())
            append(QString::fromUtf8("Not sent (%1): %2").arg(r.message, c.label));
        damaged = damaged || r.damaged;
    }
    if (damaged) {
        QStringList works = writable();
        works.removeAll("edit");
        setWritable(works);
        append(QString::fromUtf8("Sending edits was turned off to be safe."));
    }
    if (alone)
        finish(m_errors == 0);
    else
        overtaken();
}

void SyncController::finish(bool ok)
{
    if (m_paused) {
        overtaken();
        return;
    }
    m_tickTickOk = ok;
    if (!hasNotion() || choicePending("notion")) {
        syncIcloud(ok);
        return;
    }
    if (!step("syncing Notion")) {
        overtaken();
        return;
    }
    routine("Loading Notion pages...");
    NotionJob job;
    job.token = m_settings.value("notionToken").toString().toLatin1();
    job.caFile = caFile();
    job.askOwner = !m_settings.contains("notionOwner");
    job.refresh = job.findPlace = m_mode != Background;
    job.budgetMs = m_mode == Background ? kNotionBackgroundBudget : kNotionBudget;
    QString inbox;
    m_notion.fillJob(&job, &inbox);
    if (!inbox.isEmpty())
        append(inbox.trimmed());
    job.edits = m_notion.phoneEdits();
    // Many edited notes at once may mean that Remember's data is damaged.
    const int edits = job.edits.size();
    const bool held = edits > kMaxUnapproved && edits > m_approvedNotion;
    m_pendingNotion = held ? edits : 0;
    m_settings.setValue("pendingNotion", m_pendingNotion);
    QStringList waiting;
    for (int i = 0; i < edits && held; ++i)
        waiting << "Change in Notion: " + job.edits.at(i).title;
    m_settings.setValue("pendingNotionList", waiting);
    emit writeBackChanged();
    if (held) {
        append(QString("%1 edited Notion notes are waiting for your approval.").arg(edits));
        job.edits.clear();
    }
    QFutureWatcher<NotionResult> *w = new QFutureWatcher<NotionResult>(this);
    connect(w, SIGNAL(finished()), this, SLOT(onNotionFetched()));
    w->setFuture(QtConcurrent::run(notionFetch, job));
}

void SyncController::onNotionFetched()
{
    QFutureWatcher<NotionResult> *w = static_cast<QFutureWatcher<NotionResult> *>(sender());
    w->deleteLater();
    const NotionResult r = w->result();
    m_settings.sync();
    const bool alone = step("writing Notion notes");
    if (!r.tlsInfo.isEmpty())
        routine("Connection to Notion: " + r.tlsInfo);
    QString log;
    const int failed = m_notion.apply(r, &log);
    if (!log.isEmpty())
        append(log.trimmed());
    if (r.error.isEmpty()) {
        if (!r.places.isEmpty()) {
            const QString before = notionPlace();
            QStringList places = r.places.mid(0, 100);
            QString place;
            for (int i = 0; i < r.places.size(); ++i)
                if (r.places.at(i).section('|', 0, 0) == r.place)
                    place = r.places.at(i);
            if ((r.owner.isEmpty() ? m_settings.value("notionOwner").toString() : r.owner) == "workspace") {
                places.removeFirst(); // an internal connection has no private section
                if (r.place == "top")
                    place.clear();
            }
            m_settings.setValue("notionPages", places);
            m_settings.setValue("notionPlace", place);
            m_settings.setValue("notionAskPlace", r.askPlace);
            if (!notionPlace().isEmpty() && notionPlace() != before)
                append("Notion: new notes go to \"" + notionPlace() + "\". You can change it in Settings.");
        }
        m_settings.setValue("notionNeedsParent", r.needsParent);
        if (!r.roots.isEmpty() && !r.undecided)
            updateLists("notion", r.roots);
        if (r.undecided)
            append(QString("%1 new Notion pages wait, because it is not known yet what they are in.").arg(r.undecided));
        if (!r.owner.isEmpty()) {
            m_settings.setValue("notionOwner", r.owner);
            if (r.owner == "workspace")
                append("This Notion token sees only the pages shared with its connection, not new ones by themselves. "
                       "A personal access token sees all your pages.");
        }
        emit tokenChanged();
    }
    if (r.error.isEmpty() && r.seen.isEmpty())
        append("No Notion page is shared with the connection yet. In Notion open a page, then "
               "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2 > Connections > Add connection.");
    const QString line = QString("Notion: %1 pages, %2 new or changed.").arg(r.seen.size()).arg(r.changed.size());
    if (r.changed.isEmpty())
        routine(line);
    else
        append(line);
    if (r.waiting)
        append(QString("%1 more Notion pages come with the next sync.").arg(r.waiting));
    if (r.failed)
        append(QString("%1 Notion pages could not be read: %2").arg(r.failed).arg(QStringList(r.unread.mid(0, 5)).join(", ")));
    if (!r.error.isEmpty())
        append("Notion: " + r.error);
    m_written += r.seen.size();
    m_errors += failed + !r.error.isEmpty();
    if (!alone) {
        overtaken();
        return;
    }
    syncIcloud(m_tickTickOk && !failed && r.error.isEmpty());
}

void SyncController::syncIcloud(bool ok)
{
    m_othersOk = ok;
    if (!hasIcloud()) {
        if (!m_icloudSignIn.isEmpty())
            append("iCloud: left out, the sign-in still needs the six-digit code.");
        done(ok);
        return;
    }
    if (choicePending("icloud")) {
        done(ok);
        return;
    }
    if (!step("syncing iCloud")) {
        overtaken();
        return;
    }
    routine("Loading iCloud reminders" + QString(icloudNotes() ? " and notes..." : "..."));
    IcJob job;
    job.state = loadIcloud();
    job.notes = icloudNotes();
    job.budgetMs = m_mode == Background ? kIcloudBackgroundBudget : kIcloudBudget;
    job.from = m_settings.value("icloudNext").toString();
    QString inbox;
    m_icloud.fillJob(&job, &inbox);
    if (!inbox.isEmpty())
        append(inbox.trimmed());
    if (job.known.isEmpty() && m_mode != Background)
        append("The first time can take up to five minutes. Keep SyncBerry open.");
    QFutureWatcher<IcResult> *w = new QFutureWatcher<IcResult>(this);
    connect(w, SIGNAL(finished()), this, SLOT(onIcloudFetched()));
    w->setFuture(QtConcurrent::run(runIcloud, job, caFile()));
}

void SyncController::onIcloudFetched()
{
    QFutureWatcher<IcResult> *w = static_cast<QFutureWatcher<IcResult> *>(sender());
    w->deleteLater();
    const IcResult r = w->result();
    m_settings.sync();
    const bool alone = step("writing iCloud entries");
    if (alone && hasIcloud() && !saveIcloud(r.state)) // Apple renews the cookies with every sync
        append("iCloud: the session could not be saved on the phone.");
    QString log;
    const int failed = m_icloud.apply(r, &log);
    if (!log.isEmpty())
        append(log.trimmed());
    if (r.error.isEmpty() && !r.late) {
        updateLists("icloud", asLists(r.lists));
        if (!r.folders.isEmpty())
            updateLists("icnotes", asLists(r.folders));
    }
    if (r.error.isEmpty() || r.reminders || r.notes)
        routine(QString("iCloud: %1 open reminders in %2 lists, %3 notes.").arg(r.reminders).arg(r.lists.size()).arg(r.notes));
    if (!r.empty.isEmpty())
        routine("No open reminders in: " + r.empty.join(", ") + ".");
    if (r.locked)
        routine(QString("%1 locked notes are left out.").arg(r.locked));
    if (r.unreadable)
        append(QString("%1 iCloud entries could not be read.").arg(r.unreadable));
    if (r.next.isEmpty())
        m_settings.remove("icloudNext");
    else
        m_settings.setValue("icloudNext", r.next);
    if (r.late)
        append("iCloud: the time was up before everything was read. The next sync goes on from there.");
    if (r.waiting)
        append(QString("%1 more iCloud notes come with the next sync.").arg(r.waiting));
    const int edited = m_icloud.editedHere();
    if (edited)
        routine(QString("%1 iCloud entries were changed on the phone. The changes stay here, only new notes are sent to iCloud.").arg(edited));
    if (!r.error.isEmpty())
        append("iCloud: " + r.error);
    if (r.signInAgain) {
        m_settings.setValue("icloud", "ended");
        m_icloudMessage = "Apple ended the session, please sign in again.";
        append("iCloud: open SyncBerry and sign in again.");
        emit tokenChanged();
        emit signInNeeded();
    }
    m_written += r.reminders + r.notes;
    m_errors += failed + !r.error.isEmpty();
    if (!alone) {
        overtaken();
        return;
    }
    done(m_othersOk && !failed && r.error.isEmpty());
}

void SyncController::done(bool ok)
{
    tlsHttpClose();
    m_approved = m_approvedNotion = 0;
    if (m_decided) { // now, because a note may only just have arrived from Notion
        QStringList list;
        for (int i = 0; i < m_heldDeletes.size(); ++i)
            list << "Delete on the phone: " + m_store.describe(m_heldDeletes.at(i))
                    + (m_notion.hasTitle(m_store.titleOf(m_heldDeletes.at(i))) ? ", also in Notion" : "");
        m_settings.setValue("pendingList", list + m_waiting);
        emit writeBackChanged();
    }
    const QDateTime now = QDateTime::currentDateTime();
    const QString shown = now.toString("yyyy.MM.dd hh:mm");
    m_settings.setValue("lastRun", now);
    if (ok) {
        m_settings.setValue("lastSync", shown);
        if (m_mode == Background)
            m_settings.setValue("lastBackground", shown);
        append(QString::fromUtf8(m_mode == Background ? "Background sync done: %1 entries checked, %2 s."
                                                      : "Done: %1 entries checked, %2 s.")
                   .arg(m_written).arg(m_started.elapsed() / 1000));
    } else {
        append(QString("Finished with errors (%1).").arg(m_errors));
    }
    if (m_mode == Background) {
        const int waiting = m_settings.value("pending").toInt() + m_settings.value("pendingNotion").toInt();
        if (waiting > m_pendingBefore)
            emit approvalNeeded(waiting);
    }
    m_settings.sync();
    QFile::remove(QFile::decodeName(dataFile("running")));
    unlock();
    m_busy = false;
    emit busyChanged();
    if (m_mode == Background)
        emit backgroundDone();
}
