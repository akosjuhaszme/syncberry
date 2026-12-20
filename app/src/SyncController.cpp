// SPDX-License-Identifier: MIT
#include "SyncController.h"

#include <QDateTime>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>
#include <QtNetwork/QSslCertificate>
#include <QtNetwork/QSslError>
#include <QtNetwork/QSslSocket>
#include <QFile>
#include <QUrl>
#include <bb/data/JsonDataAccess>
#include <bb/system/Clipboard>

using namespace bb::pim::notebook;

static const char *kApiBase = "https://api.ticktick.com/open/v1";

SyncController::SyncController(QObject *parent)
    : QObject(parent),
      m_net(new QNetworkAccessManager(this)),
      m_service(new NotebookService(this)),
      m_store(m_service),
      m_busy(false),
      m_written(0),
      m_errors(0)
{
    // BB10 10.3.3's CA store is from ~2017 and lacks newer roots (ISRG Root X1,
    // DigiCert G2/G3, ...). Add Mozilla's current root list from the .bar assets.
    const QList<QSslCertificate> roots =
        QSslCertificate::fromPath(QString::fromLatin1("app/native/assets/cacert.pem"), QSsl::Pem);
    if (!roots.isEmpty())
        QSslSocket::addDefaultCaCertificates(roots);
    append(QString::fromUtf8("Tanúsítványok: %1 beépített gyökér betöltve.").arg(roots.size()));
    connect(m_net, SIGNAL(sslErrors(QNetworkReply*, const QList<QSslError>&)),
            this, SLOT(onSslErrors(QNetworkReply*, const QList<QSslError>&)));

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

void SyncController::onSslErrors(QNetworkReply *reply, const QList<QSslError> &errors)
{
    // Do not ignore: only log, so a failed handshake can be diagnosed from the phone.
    Q_UNUSED(reply);
    for (int i = 0; i < errors.size(); ++i) {
        const QSslError &e = errors.at(i);
        QString line = QString::fromUtf8("SSL hiba: ") + e.errorString();
        if (!e.certificate().isNull())
            line += QString::fromUtf8(" | tanúsítvány: ")
                    + e.certificate().subjectInfo(QSslCertificate::CommonName)
                    + QString::fromUtf8(" | kiadó: ")
                    + e.certificate().issuerInfo(QSslCertificate::CommonName)
                    + " / " + e.certificate().issuerInfo(QSslCertificate::Organization);
        append(line);
    }
}

QNetworkReply *SyncController::get(const QString &path)
{
    QNetworkRequest req(QUrl(QString::fromLatin1(kApiBase) + path));
    req.setRawHeader("Authorization", "Bearer " + m_settings.value("token").toString().toLatin1());
    req.setRawHeader("Accept", "application/json");
    req.setRawHeader("User-Agent", "SyncBerry/0.1 (BlackBerry 10)");
    return m_net->get(req);
}

bool SyncController::checkReply(QNetworkReply *reply, QByteArray *body)
{
    *body = reply->readAll();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() != QNetworkReply::NoError || status != 200) {
        append(QString("HTTP %1, hiba: %2 %3").arg(status).arg(int(reply->error())).arg(reply->errorString()));
        if (!body->isEmpty())
            append("Válasz: " + QString::fromUtf8(body->left(300)));
        if (reply->error() == QNetworkReply::SslHandshakeFailedError)
            append(QString::fromUtf8("Ha fent nincs \"SSL hiba\" sor, a szerver a telefon TLS verzióját/titkosítását utasítja el."));
        if (status == 401)
            append("A token érvénytelen vagy lejárt: adj meg újat.");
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
    m_written = 0;
    m_errors = 0;

    if (!m_settings.value("spikeCleaned").toBool()) {
        QString log;
        m_store.removeSpikeFolder(&log);
        m_settings.setValue("spikeCleaned", true);
        if (!log.isEmpty())
            append(log.trimmed());
    }

    append("Listák lekérése...");
    QNetworkReply *reply = get("/project");
    connect(reply, SIGNAL(finished()), this, SLOT(onProjectsReply()));
}

void SyncController::onProjectsReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply *>(sender());
    reply->deleteLater();
    QByteArray body;
    if (!checkReply(reply, &body)) {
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
        finish(m_errors == 0);
        return;
    }
    m_current = m_queue.takeFirst();
    QNetworkReply *reply = get("/project/" + QString::fromLatin1(QUrl::toPercentEncoding(m_current.id)) + "/data");
    connect(reply, SIGNAL(finished()), this, SLOT(onProjectDataReply()));
}

void SyncController::onProjectDataReply()
{
    QNetworkReply *reply = qobject_cast<QNetworkReply *>(sender());
    reply->deleteLater();
    QByteArray body;
    if (!checkReply(reply, &body)) {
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
    int ok = 0;
    for (int i = 0; i < tasks.size(); ++i) {
        TtTask t = tasks.at(i);
        if (t.projectId.isEmpty())
            t.projectId = projectId;
        if (m_store.upsert(t, m_current, folder, &log))
            ++ok;
        else
            ++m_errors;
        m_seenTasks.insert(t.id);
    }
    m_fetchedProjects.insert(projectId);
    m_written += ok;
    if (!log.isEmpty())
        append(log.trimmed());
    append(QString("%1: %2/%3 bejegyzés").arg(m_current.name).arg(ok).arg(tasks.size()));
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
