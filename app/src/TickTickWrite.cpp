// SPDX-License-Identifier: MIT
#include "TickTickWrite.h"

#include <QUrl>
#include <bb/data/JsonDataAccess>

static const char *kTestTitle = "SyncBerry próba (törölhető)";

static QString enc(const QString &s)
{
    return QString::fromLatin1(QUrl::toPercentEncoding(s));
}

static QString taskPath(const QString &projectId, const QString &taskId)
{
    return "/project/" + enc(projectId) + "/task/" + enc(taskId);
}

static bool ok(int status)
{
    return status >= 200 && status < 300;
}

static QString httpError(const char *what, int status, const QString &error)
{
    return QString::fromUtf8("%1: HTTP %2 %3").arg(QString::fromUtf8(what)).arg(status).arg(error).trimmed();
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

static bool isEmptyValue(const QVariant &v)
{
    if (!v.isValid() || v.toString() == QLatin1String("0") || v.toString() == QLatin1String("false"))
        return true;
    if (v.type() == QVariant::List)
        return v.toList().isEmpty();
    if (v.type() == QVariant::Map)
        return v.toMap().isEmpty();
    return v.toString().isEmpty();
}

// Comparable form of a field: dates by instant, checklist items without server-side ids.
static QByteArray normalized(const QString &key, const QVariant &v)
{
    if (isEmptyValue(v))
        return QByteArray();
    if (key.endsWith("Date"))
        return ttFormatDate(ttParseDate(v.toString())).toLatin1();
    if (key == QLatin1String("items")) {
        QByteArray out;
        const QVariantList items = v.toList();
        for (int i = 0; i < items.size(); ++i) {
            const QVariantMap it = items.at(i).toMap();
            out += ttToJson(it.value("title")) + (it.value("status").toInt() ? "1" : "0");
        }
        return out;
    }
    if (key == QLatin1String("tags")) {
        QStringList tags = v.toStringList();
        for (int i = 0; i < tags.size(); ++i)
            tags[i] = tags.at(i).toLower(); // TickTick may change the case
        tags.sort();
        return tags.join("\n").toUtf8();
    }
    return ttToJson(v);
}

// Fields the server maintains itself.
static bool isServerField(const QString &key)
{
    static const char *const names[] = { "etag", "modifiedTime", "createdTime", "completedTime",
                                         "focusSummaries", "creator", "deleted", "isFloating" };
    for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i)
        if (key == QLatin1String(names[i]))
            return true;
    return false;
}

// Names of the fields in which `after` differs from `wanted`.
static QStringList differences(const QVariantMap &wanted, const QVariantMap &after)
{
    QStringList out;
    for (QVariantMap::const_iterator it = wanted.constBegin(); it != wanted.constEnd(); ++it)
        if (!isServerField(it.key()) && normalized(it.key(), it.value()) != normalized(it.key(), after.value(it.key())))
            out << it.key();
    return out;
}

static void applyDue(QVariantMap *raw, const QDateTime &due)
{
    if (!due.isValid()) {
        raw->insert("dueDate", QVariant());
        raw->insert("startDate", QVariant());
        raw->insert("reminders", QVariantList()); // meaningless without a date
        return;
    }
    const QDateTime oldDue = ttParseDate(raw->value("dueDate").toString());
    const QDateTime oldStart = ttParseDate(raw->value("startDate").toString());
    // Keep the length of a task that has a start date too.
    if (oldStart.isValid() && oldDue.isValid())
        raw->insert("startDate", ttFormatDate(due.addSecs(oldDue.secsTo(oldStart))));
    else
        raw->insert("startDate", ttFormatDate(due));
    raw->insert("dueDate", ttFormatDate(due));
    // An all-day task stays all-day while only its day changes.
    if (!oldDue.isValid())
        raw->insert("isAllDay", due.time() == QTime(0, 0));
    else if (raw->value("isAllDay").toBool() && due.time() != oldDue.time())
        raw->insert("isAllDay", false);
}

static QVariantList toList(const QStringList &l)
{
    QVariantList out;
    for (int i = 0; i < l.size(); ++i)
        out << l.at(i);
    return out;
}

static TtWriteResult createTask(TtTransport *http, const TtChange &c)
{
    TtWriteResult r;
    QVariantMap raw;
    raw.insert("title", c.title);
    raw.insert("projectId", c.projectId);
    if (!c.text.isEmpty())
        raw.insert("content", c.text);
    if (!c.tags.isEmpty())
        raw.insert("tags", toList(c.tags));
    if (c.due.isValid())
        applyDue(&raw, c.due);
    QByteArray body;
    QString error;
    const int status = http->request("POST", "/task", ttToJson(raw), &body, &error);
    const QVariantMap created = ok(status) ? parseMap(body) : QVariantMap();
    const QString id = created.value("id").toString();
    if (id.isEmpty()) {
        r.message = httpError("az új feladat nem jött létre", status, error);
        return r;
    }
    r.edited = true;
    r.task = ttParseTask(created);
    QVariantMap after;
    QString ignored;
    if (getTask(http, created.value("projectId").toString(), id, &after, &ignored)) {
        r.task = ttParseTask(after);
        const QStringList lost = differences(raw, after);
        if (!lost.isEmpty())
            r.message = QString::fromUtf8("a TickTick nem vette át: ") + lost.join(", ");
    }
    return r;
}

TtWriteResult ttWriteChange(TtTransport *http, const TtChange &c)
{
    if (c.taskId.isEmpty())
        return createTask(http, c);

    TtWriteResult r;
    QVariantMap raw;
    if (!getTask(http, c.projectId, c.taskId, &raw, &r.message))
        return r;
    r.task = ttParseTask(raw);
    if (raw.value("status").toInt() != 0 || ttFingerprint(r.task) != c.expected) {
        r.message = QString::fromUtf8("közben változott a TickTickben, most nem küldtem el");
        return r;
    }
    QByteArray body;
    QString error;
    if (c.setTitle || c.setText || c.setDue || c.setTags) {
        if (c.setDue && r.task.repeating) {
            r.message = QString::fromUtf8("ismétlődő feladat határidejét nem módosítom");
            return r;
        }
        if (c.setText && !r.task.textEditable) {
            r.message = QString::fromUtf8("ennek a feladatnak a szövege nem küldhető vissza");
            return r;
        }
        // Send the whole task back, so nothing is lost if TickTick replaces it.
        QVariantMap wanted;
        for (QVariantMap::const_iterator it = raw.constBegin(); it != raw.constEnd(); ++it)
            if (it.value().isValid() && !isServerField(it.key()))
                wanted.insert(it.key(), it.value());
        if (c.setTitle)
            wanted.insert("title", c.title);
        if (c.setText)
            wanted.insert("content", c.text);
        if (c.setTags)
            wanted.insert("tags", toList(c.tags));
        if (c.setDue)
            applyDue(&wanted, c.due);
        const int status = http->request("POST", "/task/" + enc(c.taskId), ttToJson(wanted), &body, &error);
        if (!ok(status)) {
            r.message = httpError("a módosítás nem sikerült", status, error);
            return r;
        }
        QVariantMap after;
        if (!getTask(http, c.projectId, c.taskId, &after, &r.message))
            return r;
        r.task = ttParseTask(after);
        const QStringList diff = differences(wanted, after);
        if (!diff.isEmpty()) {
            r.damaged = true;
            r.message = QString::fromUtf8("a visszaolvasott feladat eltér ebben: ") + diff.join(", ");
            return r;
        }
        r.edited = true;
    }
    if (c.complete) {
        if (r.task.repeating) {
            r.message = QString::fromUtf8("ismétlődő feladatot nem pipálok ki, tedd meg a TickTickben");
            return r;
        }
        const int status = http->request("POST", taskPath(c.projectId, c.taskId) + "/complete", QByteArray(), &body, &error);
        if (!ok(status)) {
            r.message = httpError("a kipipálás nem sikerült", status, error);
            return r;
        }
        QVariantMap after;
        if (!getTask(http, c.projectId, c.taskId, &after, &r.message))
            return r;
        r.task = ttParseTask(after);
        r.completed = r.task.completed;
        if (!r.completed)
            r.message = QString::fromUtf8("a TickTick szerint még nyitott");
    }
    return r;
}

static bool step(QStringList *log, const char *name, bool good, const QString &detail)
{
    *log << QString::fromUtf8("Írási próba, %1: %2").arg(QString::fromUtf8(name),
            good ? QString("rendben") : QString::fromUtf8("HIBA ") + detail);
    return good;
}

bool ttWriteSelfTest(TtTransport *http, QStringList *log)
{
    const QDateTime due = QDateTime(QDate::currentDate().addDays(2), QTime(10, 0));
    // A checklist with every kind of field that a careless update could wipe.
    QVariantMap raw, item;
    item.insert("title", "elem");
    raw.insert("title", QString::fromUtf8(kTestTitle));
    raw.insert("desc", QString::fromUtf8("árvíztűrő \"leírás\"\n2. sor"));
    raw.insert("items", QVariantList() << item);
    raw.insert("priority", 3);
    raw.insert("tags", QVariantList() << "syncberry");
    raw.insert("startDate", ttFormatDate(due));
    raw.insert("dueDate", ttFormatDate(due));
    raw.insert("reminders", QVariantList() << "TRIGGER:PT0S");
    QByteArray body;
    QString error;
    const int status = http->request("POST", "/task", ttToJson(raw), &body, &error);
    const QVariantMap created = ok(status) ? parseMap(body) : QVariantMap();
    const QString id = created.value("id").toString();
    const QString project = created.value("projectId").toString();
    if (!step(log, "létrehozás", !id.isEmpty(), httpError("", status, error)))
        return false;

    bool good = true;
    QVariantMap now;
    QString message;
    good = getTask(http, project, id, &now, &message);
    if (good) {
        const QStringList diff = differences(raw, now);
        message = diff.join(", ");
        good = diff.isEmpty();
    }
    step(log, "visszaolvasás", good, message);

    if (good) {
        TtChange c;
        c.taskId = id;
        c.projectId = project;
        c.expected = ttFingerprint(ttParseTask(now));
        c.setTitle = c.setDue = c.setTags = true;
        c.title = QString::fromUtf8(kTestTitle) + " 2";
        c.due = due.addDays(1);
        c.tags = QStringList() << "syncberry" << "syncberry2";
        TtWriteResult r = ttWriteChange(http, c);
        good = step(log, "szerkesztés", r.edited, r.message);
        if (good) {
            TtChange undated;
            undated.taskId = id;
            undated.projectId = project;
            undated.expected = ttFingerprint(r.task);
            undated.setDue = true;
            r = ttWriteChange(http, undated);
            good = step(log, "határidő törlése", r.edited, r.message);
        }
        if (good) {
            TtChange done;
            done.taskId = id;
            done.projectId = project;
            done.expected = ttFingerprint(r.task);
            done.complete = true;
            r = ttWriteChange(http, done);
            good = step(log, "kipipálás", r.completed, r.message);
        }
    }
    // Only ever deletes the task created above.
    const int deleted = http->request("DELETE", taskPath(project, id), QByteArray(), &body, &error);
    if (!ok(deleted))
        step(log, "próbafeladat törlése (kézzel törölhető)", false, httpError("", deleted, error));
    return good;
}
