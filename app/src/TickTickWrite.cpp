// SPDX-License-Identifier: MIT
#include "TickTickWrite.h"

#include <QUrl>
#include <bb/data/JsonDataAccess>

static QString taskPath(const QString &projectId, const QString &taskId)
{
    return "/project/" + QString::fromLatin1(QUrl::toPercentEncoding(projectId))
        + "/task/" + QString::fromLatin1(QUrl::toPercentEncoding(taskId));
}

static bool ok(int status)
{
    return status >= 200 && status < 300;
}

static QString httpError(const char *what, int status, const QString &error)
{
    return QString::fromUtf8("%1 (HTTP %2 %3)").arg(QString::fromUtf8(what)).arg(status).arg(error);
}

static QVariantMap parseMap(const QByteArray &json)
{
    bb::data::JsonDataAccess access;
    const QVariant v = access.loadFromBuffer(json);
    return access.hasError() ? QVariantMap() : v.toMap();
}

static bool getTask(TtTransport *http, const QString &projectId, const QString &taskId,
                    QVariantMap *raw, QString *message)
{
    QByteArray body;
    QString error;
    const int status = http->request("GET", taskPath(projectId, taskId), QByteArray(), &body, &error);
    *raw = ok(status) ? parseMap(body) : QVariantMap();
    if (raw->value("id").toString() == taskId)
        return true;
    *message = httpError("a feladat nem olvasható", status, error);
    return false;
}

QString ttComplete(TtTransport *http, const TtCompletion &c)
{
    QVariantMap raw;
    QString message;
    if (!getTask(http, c.projectId, c.taskId, &raw, &message))
        return message;
    const TtTask before = ttParseTask(raw);
    if (raw.value("status").toInt() != 0 || ttFingerprint(before) != c.expected)
        return QString::fromUtf8("közben változott a TickTickben");
    if (before.repeating)
        return QString::fromUtf8("ismétlődő feladat, ezt a TickTickben pipáld ki");

    QByteArray body;
    QString error;
    const int status = http->request("POST", taskPath(c.projectId, c.taskId) + "/complete", QByteArray(), &body, &error);
    if (!ok(status))
        return httpError("a TickTick nem fogadta el", status, error);
    if (!getTask(http, c.projectId, c.taskId, &raw, &message))
        return message;
    return ttParseTask(raw).completed ? QString() : QString::fromUtf8("a TickTick szerint még nyitott");
}

static bool step(QStringList *log, const char *name, bool good, const QString &detail)
{
    *log << QString::fromUtf8("Írási próba, %1: %2").arg(QString::fromUtf8(name),
            good ? QString("rendben") : "HIBA, " + detail);
    return good;
}

bool ttWriteSelfTest(TtTransport *http, QStringList *log)
{
    QVariantMap raw;
    raw.insert("title", QString::fromUtf8("SyncBerry próba (törölhető)"));
    QByteArray body;
    QString error;
    const int status = http->request("POST", "/task", ttToJson(raw), &body, &error);
    const QVariantMap created = ok(status) ? parseMap(body) : QVariantMap();
    TtCompletion c;
    c.taskId = created.value("id").toString();
    c.projectId = created.value("projectId").toString();
    if (!step(log, "létrehozás", !c.taskId.isEmpty(), httpError("nem jött létre", status, error)))
        return false;

    QVariantMap now;
    QString message;
    bool good = getTask(http, c.projectId, c.taskId, &now, &message);
    if (good) {
        c.expected = ttFingerprint(ttParseTask(now));
        message = ttComplete(http, c);
        good = message.isEmpty();
    }
    step(log, "kipipálás", good, message);

    // Only ever deletes the task created above.
    const int deleted = http->request("DELETE", taskPath(c.projectId, c.taskId), QByteArray(), &body, &error);
    step(log, "próbafeladat törlése", ok(deleted), httpError("töröld kézzel", deleted, error));
    return good;
}
