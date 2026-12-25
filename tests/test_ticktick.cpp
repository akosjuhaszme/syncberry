// SPDX-License-Identifier: MIT
// Reading TickTick's answers, and writing to a fake TickTick.
#include "TickTickWrite.h"
#include "check.h"

#include <QJsonDocument>
#include <QMap>

static QString u8(const char *s) { return QString::fromUtf8(s); }

static QVariantMap json(const char *text)
{
    return QJsonDocument::fromJson(QByteArray(text).replace('\'', '"')).toVariant().toMap();
}

// Keeps whole tasks, like TickTick. "Broken" fields get lost at every update.
struct FakeTickTick : public TtTransport {
    QMap<QString, QVariantMap> tasks; // by task id
    QStringList broken, calls;
    int next, failWith;
    FakeTickTick() : next(1), failWith(0) {}

    int answer(const QString &id, QByteArray *reply)
    {
        if (!tasks.contains(id))
            return 404;
        *reply = ttToJson(tasks.value(id));
        return 200;
    }
    virtual int request(const char *method, const QString &path, const QByteArray &body, QByteArray *reply, QString *)
    {
        const QString m = method;
        calls << m + " " + path;
        reply->clear();
        if (failWith && m != "GET")
            return failWith;
        const QVariantMap sent = QJsonDocument::fromJson(body).toVariant().toMap();
        const QStringList p = path.split('/', QString::SkipEmptyParts);
        if (m == "POST" && path == "/task") {
            const QString id = QString("t%1").arg(next++);
            QVariantMap t = sent;
            t["id"] = id;
            t["status"] = 0;
            t["etag"] = "new";
            if (!t.contains("projectId"))
                t["projectId"] = "inbox1";
            tasks[id] = t;
            return answer(id, reply);
        }
        if (m == "POST" && p.size() == 2) { // /task/{id}
            QVariantMap t = sent;
            for (int i = 0; i < broken.size(); ++i)
                t.remove(broken.at(i));
            t["etag"] = "changed";
            tasks[p.at(1)] = t;
            return answer(p.at(1), reply);
        }
        if (p.size() == 5 && p.at(4) == "complete") {
            tasks[p.at(3)]["status"] = 2;
            return 200;
        }
        if (p.size() == 4 && m == "DELETE")
            return tasks.remove(p.at(3)) ? 200 : 404;
        if (p.size() == 4)
            return answer(p.at(3), reply);
        QVariantList list; // /project/{id}/data
        for (QMap<QString, QVariantMap>::const_iterator it = tasks.constBegin(); it != tasks.constEnd(); ++it)
            if (it.value().value("projectId") == p.at(1))
                list << it.value();
        QVariantMap data;
        data["tasks"] = list;
        *reply = ttToJson(data);
        return 200;
    }
};

static void testParse()
{
    CHECK(ttFormatDate(ttParseDate("2026-12-24T03:00:00.000+0100")) == "2026-12-24T02:00:00+0000");
    CHECK(ttFormatDate(ttParseDate("2026-12-24T03:00:00-05:30")) == "2026-12-24T08:30:00+0000");
    CHECK(!ttParseDate("tomorrow").isValid());

    const TtTask t = ttParseTask(json("{'id':'a','title':'T','desc':'d','kind':'CHECKLIST','tags':['two words'],"
                                      "'items':[{'title':'x','status':1},{'title':'y','status':0}]}"));
    CHECK(t.text == u8("d\n\xE2\x98\x91 x\n\xE2\x98\x90 y"));
    CHECK(t.tags == QStringList("two_words") && t.rawTags == QStringList("two words"));
    CHECK(t.hasItems && !t.textEditable && !t.completed && !t.repeating);

    // An answer without tasks gives an empty list, not a crash.
    CHECK(ttParseProjectData(json("{'errorCode':'x'}")).isEmpty());
    CHECK(ttParseProjects(json("{'errorCode':'x'}")).isEmpty());

    TtTask other = t;
    CHECK(ttFingerprint(other) == ttFingerprint(t));
    other.title = "U";
    CHECK(ttFingerprint(other) != ttFingerprint(t));

    QVariantMap m;
    m["n"] = 1766534400000.0;
    m["s"] = u8("\"\xC3\xA1\"\n\t");
    CHECK(ttToJson(m) == "{\"n\":1766534400000,\"s\":\"\\\"\xC3\xA1\\\"\\n\\u0009\"}");
}

static void testText()
{
    QString body;
    QStringList tags;
    ttSplitTags("text\n\n#one #two", &body, &tags);
    CHECK(body == "text" && tags == (QStringList() << "one" << "two"));
    ttSplitTags("#1 priority", &body, &tags);
    CHECK(body == "#1 priority" && tags.isEmpty());
    ttSplitTags("## heading", &body, &tags);
    CHECK(tags.isEmpty());

    CHECK(ttHtmlToText("<html><head><style>p{}</style></head><body><div>a &amp; b</div>\n<div>c<br/>d</div></body></html>")
          == "a & b\nc\nd");
    CHECK(ttHtmlToText("plain\ntext") == "plain\ntext");
    CHECK(ttHtmlToText("a&#233;&unknown; <") == u8("a\xC3\xA9&unknown;"));
    CHECK(!ttHtmlSkeleton("<div title=\"secret\">secret</div>").contains("secret"));
}

static TtChange changeOf(const FakeTickTick &server, const QString &id)
{
    TtChange c;
    c.taskId = id;
    c.projectId = server.tasks.value(id).value("projectId").toString();
    c.expected = ttFingerprint(ttParseTask(server.tasks.value(id)));
    return c;
}

static void testWrite()
{
    FakeTickTick server;
    server.tasks["a"] = json("{'id':'a','projectId':'p','title':'old','content':'text','status':0,'priority':3,"
                             "'startDate':'2026-12-24T08:00:00+0000','dueDate':'2026-12-24T10:00:00+0000','etag':'1'}");
    TtChange c = changeOf(server, "a");
    c.setTitle = c.setDue = true;
    c.title = "new";
    c.due = ttParseDate("2026-12-25T11:00:00+0000");
    TtWriteResult r = ttWriteChange(&server, c);
    CHECK(r.edited && !r.damaged && r.message.isEmpty());
    QVariantMap now = server.tasks.value("a");
    CHECK(now["title"] == "new" && now["content"] == "text" && now["priority"].toInt() == 3);
    CHECK(now["startDate"] == "2026-12-25T09:00:00+0000"); // keeps its length of two hours
    CHECK(r.fingerprint == ttFingerprint(ttParseTask(now)));

    // The same change again is based on an old version: nothing is sent.
    server.calls.clear();
    r = ttWriteChange(&server, c);
    CHECK(!r.edited && !r.message.isEmpty() && server.calls.filter("POST").isEmpty());

    c = changeOf(server, "a");
    c.complete = true;
    CHECK(ttWriteChange(&server, c).completed);
    CHECK(server.tasks["a"]["status"].toInt() == 2);

    // A field that gets lost is noticed.
    server.tasks["b"] = json("{'id':'b','projectId':'p','title':'t','status':0,'priority':5}");
    server.broken << "priority";
    c = changeOf(server, "b");
    c.setTitle = true;
    c.title = "u";
    r = ttWriteChange(&server, c);
    CHECK(r.damaged && !r.edited && r.message.contains("priority"));
    server.broken.clear();

    // Repeating tasks are not completed from the phone.
    server.tasks["c"] = json("{'id':'c','projectId':'p','title':'t','status':0,'repeatFlag':'RRULE:FREQ=DAILY'}");
    c = changeOf(server, "c");
    c.complete = true;
    CHECK(!ttWriteChange(&server, c).completed && server.tasks["c"]["status"].toInt() == 0);
}

static void testCreateAndDelete()
{
    FakeTickTick server;
    TtChange c;
    c.entryId = "e";
    c.projectId = "p";
    c.title = "new task";
    c.tags << "home";
    TtWriteResult r = ttWriteChange(&server, c);
    CHECK(!r.createdId.isEmpty() && r.message.isEmpty() && server.tasks.contains(r.createdId));
    const QString id = r.createdId;

    // Refused for certain, or perhaps created although the server failed.
    server.failWith = 400;
    CHECK(ttWriteChange(&server, c).rejected);
    server.failWith = 500;
    r = ttWriteChange(&server, c);
    CHECK(!r.rejected && r.createdId.isEmpty() && !r.message.isEmpty());
    server.failWith = 0;

    TtChange gone = changeOf(server, id);
    gone.remove = true;
    server.tasks[id]["title"] = "changed meanwhile";
    r = ttWriteChange(&server, gone);
    CHECK(r.rejected && !r.removed && server.tasks.contains(id));
    gone = changeOf(server, id);
    gone.remove = true;
    CHECK(ttWriteChange(&server, gone).removed && !server.tasks.contains(id));
    CHECK(ttWriteChange(&server, gone).removed); // already gone counts too
}

static void testFate()
{
    FakeTickTick server;
    server.tasks["open"] = json("{'id':'open','projectId':'p','status':0}");
    server.tasks["done"] = json("{'id':'done','projectId':'p','status':2}");
    server.tasks["moved"] = json("{'id':'moved','projectId':'hidden','status':0}");
    QString why;
    const QStringList none, fetched("p");
    CHECK(ttTaskFate(&server, "p", "done", none, fetched, none, &why) == TtFateCompleted);
    CHECK(ttTaskFate(&server, "p", "open", none, fetched, none, &why) == TtFateUnknown);
    CHECK(ttTaskFate(&server, "p", "moved", none, fetched, none, &why) == TtFateUnknown);
    CHECK(ttTaskFate(&server, "p", "missing", none, fetched, none, &why) == TtFateDeleted);
}

static void testSelfTest()
{
    FakeTickTick server;
    QStringList log;
    const QStringList works = ttWriteSelfTest(&server, &log);
    const QStringList all = QStringList() << "create" << "edit" << "tags" << "cleardue" << "complete" << "checklist" << "delete";
    for (int i = 0; i < all.size(); ++i)
        CHECK(works.contains(all.at(i)));
    CHECK(server.tasks.isEmpty()); // cleans up after itself
}

int main()
{
    testParse();
    testText();
    testWrite();
    testCreateAndDelete();
    testFate();
    testSelfTest();
    return result("ticktick");
}
