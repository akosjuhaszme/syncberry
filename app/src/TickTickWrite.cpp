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
    *message = httpError("the task cannot be read", status, error);
    return false;
}

// How a task reads: "done", "404", "flag" (marked deleted), "empty", "open", or "HTTP <status>".
static QString taskReading(TtTransport *http, const QString &projectId, const QString &taskId, QVariantMap *raw)
{
    QByteArray body;
    QString error;
    const int status = http->request("GET", taskPath(projectId, taskId), QByteArray(), &body, &error);
    *raw = QVariantMap();
    if (status == 404)
        return "404";
    if (!ok(status))
        return QString("HTTP %1").arg(status);
    if (body.trimmed().isEmpty() || body.trimmed() == "null" || body.trimmed() == "{}")
        return "empty";
    *raw = parseMap(body);
    if (raw->value("id").toString() != taskId)
        return QString::fromUtf8("other answer");
    if (raw->value("deleted").toInt() != 0 || raw->value("deleted").toString() == QLatin1String("true"))
        return "flag";
    return raw->value("status").toInt() != 0 ? "done" : "open";
}

static bool readsDeleted(const QString &reading, const QStringList &learned)
{
    return reading == QLatin1String("404") || reading == QLatin1String("flag") || learned.contains("gone:" + reading);
}

static bool isGoneFrom(TtTransport *http, const QString &projectId, const QString &taskId)
{
    QByteArray body;
    QString error;
    const QString list = projectId.startsWith("inbox") ? QString("inbox") : projectId;
    const int status = http->request("GET", "/project/" + QString::fromLatin1(QUrl::toPercentEncoding(list)) + "/data",
                                     QByteArray(), &body, &error);
    return ok(status) && parseMap(body).contains("tasks") && !body.contains(taskId.toUtf8());
}

TtFate ttTaskFate(TtTransport *http, const QString &projectId, const QString &taskId,
                  const QStringList &learned, const QStringList &fetchedProjects,
                  const QStringList &otherProjects, QString *detail)
{
    QVariantMap raw;
    *detail = taskReading(http, projectId, taskId, &raw);
    if (*detail == QLatin1String("done"))
        return TtFateCompleted;
    const bool deleted = readsDeleted(*detail, learned);
    const QString now = raw.value("projectId").toString();
    // The inbox may be known by its short name only.
    if (!raw.isEmpty() && now != projectId && !(projectId == QLatin1String("inbox") && now.startsWith("inbox"))) {
        if (!fetchedProjects.contains(now) && !(now.startsWith("inbox") && fetchedProjects.contains("inbox"))) {
            *detail = "moved to a list that TickTick does not show to SyncBerry";
            return TtFateUnknown;
        }
        // Moved, then deleted? Only if its new list does not have it now either.
        if (!deleted || !isGoneFrom(http, now, taskId)) {
            *detail = "moved to another list just now";
            return TtFateUnknown;
        }
    }
    if (!deleted) {
        if (*detail == QLatin1String("open"))
            *detail = "TickTick says it is open, but its list does not have it";
        return TtFateUnknown;
    }
    for (int i = 0; i < otherProjects.size(); ++i) {
        const QString other = taskReading(http, otherProjects.at(i), taskId, &raw);
        if (other != QLatin1String("404") && other != QLatin1String("flag") && other != QLatin1String("empty")) {
            *detail = QString::fromUtf8("may have moved to a closed list");
            return TtFateUnknown;
        }
    }
    return TtFateDeleted;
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
    static const char *const names[] = { "etag", "etimestamp", "modifiedTime", "createdTime", "completedTime",
                                         "focusSummaries", "creator", "deleted", "isFloating" };
    for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i)
        if (key == QLatin1String(names[i]))
            return true;
    return false;
}

// Names of the fields in which `after` differs from `wanted` (the position in the list aside).
static QStringList differences(const QVariantMap &wanted, const QVariantMap &after)
{
    QStringList out;
    for (QVariantMap::const_iterator it = wanted.constBegin(); it != wanted.constEnd(); ++it)
        if (!isServerField(it.key()) && it.key() != QLatin1String("sortOrder")
                && normalized(it.key(), it.value()) != normalized(it.key(), after.value(it.key())))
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
    if (!oldDue.isValid()) // without a time zone TickTick could take midnight for another day
        raw->insert("isAllDay", due.time() == QTime(0, 0) && !raw->value("timeZone").toString().isEmpty());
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

static void editTask(TtTransport *http, const TtChange &c, const QVariantMap &raw, TtWriteResult *r)
{
    // Send the whole task back, so nothing is lost if TickTick replaces it.
    QVariantMap wanted;
    for (QVariantMap::const_iterator it = raw.constBegin(); it != raw.constEnd(); ++it)
        if (it.value().isValid() && !isServerField(it.key()))
            wanted.insert(it.key(), it.value());
    QStringList requested;
    if (c.setTitle) {
        wanted.insert("title", c.title);
        requested << "title";
    }
    if (c.setText) {
        wanted.insert("content", c.text);
        requested << "content";
    }
    if (c.setTags) {
        wanted.insert("tags", toList(c.tags));
        requested << "tags";
    }
    if (c.setDue) {
        applyDue(&wanted, c.due);
        requested << "dueDate" << "startDate" << "isAllDay" << "reminders";
    }
    QByteArray body;
    QString error;
    const int status = http->request("POST", "/task/" + QString::fromLatin1(QUrl::toPercentEncoding(c.taskId)),
                                     ttToJson(wanted), &body, &error);
    if (!ok(status)) {
        r->message = httpError("TickTick refused it", status, error);
        return;
    }
    QVariantMap after;
    if (!getTask(http, c.projectId, c.taskId, &after, &r->message))
        return;
    r->fingerprint = ttFingerprint(ttParseTask(after));
    const QStringList diff = differences(wanted, after);
    for (int i = 0; i < diff.size(); ++i)
        r->damaged = r->damaged || !requested.contains(diff.at(i));
    if (r->damaged)
        r->message = QString::fromUtf8("something else changed in TickTick too: ") + diff.join(", ");
    else if (!diff.isEmpty())
        r->message = QString::fromUtf8("TickTick did not take over: ") + diff.join(", ");
    else
        r->edited = true;
}

static TtWriteResult createTask(TtTransport *http, const TtChange &c)
{
    TtWriteResult r;
    QVariantMap wanted;
    wanted.insert("title", c.title);
    wanted.insert("projectId", c.projectId);
    if (!c.text.isEmpty())
        wanted.insert("content", c.text);
    if (!c.tags.isEmpty())
        wanted.insert("tags", toList(c.tags));
    if (c.due.isValid()) {
        if (!c.timeZone.isEmpty())
            wanted.insert("timeZone", c.timeZone);
        applyDue(&wanted, c.due);
    }
    QByteArray body;
    QString error;
    const int status = http->request("POST", "/task", ttToJson(wanted), &body, &error);
    const QVariantMap created = ok(status) ? parseMap(body) : QVariantMap();
    r.createdId = created.value("id").toString();
    if (r.createdId.isEmpty()) {
        r.rejected = status >= 400 && status < 500;
        r.message = httpError("not created", status, error);
        return r;
    }
    QVariantMap after;
    QString ignored;
    if (!getTask(http, c.projectId, r.createdId, &after, &ignored))
        after = created;
    r.fingerprint = ttFingerprint(ttParseTask(after));
    const QStringList diff = differences(wanted, after);
    if (!diff.isEmpty())
        r.message = QString::fromUtf8("created, but TickTick did not take over: ") + diff.join(", ");
    return r;
}

static TtWriteResult removeTask(TtTransport *http, const TtChange &c)
{
    TtWriteResult r;
    QVariantMap raw;
    const QString reading = taskReading(http, c.projectId, c.taskId, &raw);
    if (reading == QLatin1String("404") || reading == QLatin1String("flag")) {
        r.removed = true;
        return r;
    }
    if (raw.isEmpty()) {
        r.message = QString::fromUtf8("the task cannot be read (%1)").arg(reading);
        return r;
    }
    const bool done = reading == QLatin1String("done");
    if (c.expected.isEmpty() ? !done : (done || ttFingerprint(ttParseTask(raw)) != c.expected)) {
        r.rejected = true;
        r.message = QString::fromUtf8("changed in TickTick meanwhile, so it is not deleted");
        return r;
    }
    QByteArray body;
    QString error;
    const int status = http->request("DELETE", taskPath(c.projectId, c.taskId), QByteArray(), &body, &error);
    r.removed = ok(status);
    if (!r.removed)
        r.message = httpError("TickTick did not delete it", status, error);
    return r;
}

TtWriteResult ttWriteChange(TtTransport *http, const TtChange &c)
{
    if (c.isNew())
        return createTask(http, c);
    if (c.remove)
        return removeTask(http, c);

    TtWriteResult r;
    QVariantMap raw;
    if (!getTask(http, c.projectId, c.taskId, &raw, &r.message))
        return r;
    const TtTask before = ttParseTask(raw);
    if (raw.value("status").toInt() != 0 || ttFingerprint(before) != c.expected) {
        r.message = QString::fromUtf8("changed in TickTick meanwhile");
        return r;
    }
    if (c.isEdit()) {
        editTask(http, c, raw, &r);
        if (!r.edited)
            return r;
    }
    if (!c.complete)
        return r;
    if (before.repeating) {
        r.message = QString::fromUtf8("repeating task, complete it in TickTick");
        return r;
    }
    QByteArray body;
    QString error;
    const int status = http->request("POST", taskPath(c.projectId, c.taskId) + "/complete", QByteArray(), &body, &error);
    if (!ok(status)) {
        r.message = httpError("TickTick refused completing it", status, error);
        return r;
    }
    if (!getTask(http, c.projectId, c.taskId, &raw, &r.message))
        return r;
    r.completed = ttParseTask(raw).completed;
    if (!r.completed)
        r.message = QString::fromUtf8("still open according to TickTick");
    return r;
}

static bool step(QStringList *log, const char *name, bool good, const QString &detail)
{
    *log << QString::fromUtf8("Write test, %1: %2").arg(QString::fromUtf8(name),
            good ? QString("OK") : "ERROR, " + detail);
    return good;
}

// A throwaway task of the self-test.
struct TestTask {
    QString id, projectId, fingerprint;
};

// *complete is set if TickTick took over every field.
static bool createTestTask(TtTransport *http, QVariantMap raw, TestTask *t, bool *complete, QStringList *log)
{
    raw.insert("title", QString::fromUtf8("SyncBerry test (can be deleted)"));
    raw.insert("priority", 3);
    QByteArray body;
    QString error;
    const int status = http->request("POST", "/task", ttToJson(raw), &body, &error);
    const QVariantMap created = ok(status) ? parseMap(body) : QVariantMap();
    t->id = created.value("id").toString();
    t->projectId = created.value("projectId").toString();
    if (t->id.isEmpty())
        return step(log, "creating", false, httpError("not created", status, error));
    QVariantMap now;
    QString message;
    if (getTask(http, t->projectId, t->id, &now, &message)) {
        t->fingerprint = ttFingerprint(ttParseTask(now));
        const QStringList diff = differences(raw, now);
        *complete = diff.isEmpty();
        if (!diff.isEmpty())
            *log << QString::fromUtf8("Write test: left out when creating: ") + diff.join(", ");
    }
    return true;
}

static bool tryChange(TtTransport *http, TestTask *t, TtChange c, const char *name, QStringList *log)
{
    c.taskId = t->id;
    c.projectId = t->projectId;
    c.expected = t->fingerprint;
    const TtWriteResult r = ttWriteChange(http, c);
    if (!r.fingerprint.isEmpty())
        t->fingerprint = r.fingerprint;
    return step(log, name, r.message.isEmpty(), r.message);
}

// Only ever called with a task the self-test created.
static bool deleteTestTask(TtTransport *http, const TestTask &t, QStringList *log)
{
    QByteArray body;
    QString error;
    const int status = http->request("DELETE", taskPath(t.projectId, t.id), QByteArray(), &body, &error);
    return step(log, "deleting the test task", ok(status), httpError("delete it by hand", status, error));
}

// Deletes an open throwaway task and learns how a deleted task reads.
static void tryDelete(TtTransport *http, QStringList *works, QStringList *log)
{
    TestTask t;
    bool complete = false;
    if (!createTestTask(http, QVariantMap(), &t, &complete, log) || !deleteTestTask(http, t, log))
        return;
    QVariantMap raw;
    const QString reading = taskReading(http, t.projectId, t.id, &raw);
    bool good = reading == QLatin1String("404") || reading == QLatin1String("flag");
    if (reading == QLatin1String("open") || reading == QLatin1String("empty")) {
        // Still readable: it counts as deleted if its list no longer has it.
        good = isGoneFrom(http, t.projectId, t.id);
        if (good)
            *works << "gone:" + reading;
    }
    if (step(log, "recognising a deletion", good, QString::fromUtf8("the deleted task reads as: ") + reading))
        *works << "delete";
    *log << QString::fromUtf8("Write test, a deleted task reads as: ") + reading;
}

QStringList ttWriteSelfTest(TtTransport *http, QStringList *log)
{
    QStringList works;
    const QDateTime due(QDate::currentDate().addDays(2), QTime(10, 0));

    // Every kind of field a careless update could wipe.
    QVariantMap raw;
    raw.insert("content", QString::fromUtf8("accents \xC3\xA1\xC5\xB1 and \"quotes\"\nline 2"));
    raw.insert("tags", QVariantList() << "syncberry");
    raw.insert("startDate", ttFormatDate(due));
    raw.insert("dueDate", ttFormatDate(due));
    raw.insert("reminders", QVariantList() << "TRIGGER:PT0S");
    TestTask task;
    bool created = false;
    if (!createTestTask(http, raw, &task, &created, log))
        return works;
    if (created) {
        step(log, "creating", true, QString());
        works << "create";
    }
    TtChange edit;
    edit.setTitle = edit.setText = edit.setDue = true;
    edit.title = QString::fromUtf8("SyncBerry test 2 (can be deleted)");
    edit.text = QString::fromUtf8("edited text \xC3\xA1\n\nline 3");
    edit.due = due.addDays(1);
    if (tryChange(http, &task, edit, "editing", log)) {
        works << "edit";
        TtChange tags;
        tags.setTags = true;
        tags.tags << "syncberry" << "syncberry2";
        if (tryChange(http, &task, tags, "tags", log))
            works << "tags";
        TtChange undated;
        undated.setDue = true;
        if (tryChange(http, &task, undated, "clearing the due date", log))
            works << "cleardue";
    }
    TtChange done;
    done.complete = true;
    if (tryChange(http, &task, done, "completing", log))
        works << "complete";
    deleteTestTask(http, task, log);

    if (works.contains("edit")) {
        QVariantMap a, b, list;
        a.insert("title", "one");
        a.insert("status", 1);
        b.insert("title", QString::fromUtf8("two"));
        b.insert("status", 0);
        list.insert("desc", QString::fromUtf8("description"));
        list.insert("items", QVariantList() << a << b);
        TestTask checklist;
        if (createTestTask(http, list, &checklist, &created, log)) {
            TtChange rename;
            rename.setTitle = true;
            rename.title = edit.title;
            if (tryChange(http, &checklist, rename, "checklist", log))
                works << "checklist";
            deleteTestTask(http, checklist, log);
        }
    }
    tryDelete(http, &works, log);
    return works;
}
