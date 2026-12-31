// SPDX-License-Identifier: MIT
// New notes written on the phone going to a fake Notion, with a fake Remember.
#include "NotionFetch.h"
#include "NotionStore.h"
#include "RememberStore.h"
#include "TickTickParse.h"
#include "TlsHttp.h"
#include "check.h"

#include <QCoreApplication>
#include <QTemporaryDir>

using namespace bb::pim::notebook;

QString rememberPlainText(const NotebookEntry &entry) { return entry.description().text(); }

static const char *kHome = "11111111-1111-1111-1111-111111111111";
static const char *kOther = "22222222-2222-2222-2222-222222222222";
static const char *kNew = "33333333-3333-3333-3333-333333333333";

static const char *kText = "44444444-4444-4444-4444-444444444444";

static const char *kBase = "55555555-5555-5555-5555-555555555555";

static struct {
    QByteArray otherIn;    // what kOther is in
    int baseStatus, asked; // the database kBase
    bool internal;         // the token may not make top-level pages
    int status;            // the answer to a new page
    bool made;             // Notion has the new page
    int unreadable;        // status for reading kOther
    QList<QByteArray> posts;
} notion;

// parent: "workspace", or "<kind>\":\"<id>"
static std::string pageJson(const char *id, const char *title, const char *parent)
{
    const QByteArray now = QDateTime::currentDateTime().toUTC().toString("yyyy-MM-ddTHH:mm:ss.000Z").toLatin1();
    return (QByteArray("{\"object\":\"page\",\"id\":\"") + id + "\",\"created_time\":\"" + now
            + "\",\"last_edited_time\":\"2026-12-30T10:00:00.000Z\",\"in_trash\":false,\"parent\":{\"" + (qstrcmp(parent, "workspace") ? QByteArray(parent) : QByteArray("type\":\"workspace"))
            + "\"},\"properties\":{\"title\":{\"type\":\"title\",\"title\":[{\"plain_text\":\"" + title + "\"}]}}}").constData();
}

void tlsHttpClose() {}

TlsHttpResult tlsHttpRequest(const std::string &method, const std::string &, const std::string &path,
                             const std::vector<std::string> &, const std::string &body, const std::string &, int)
{
    TlsHttpResult r;
    r.status = 200;
    if (path == "/v1/pages") {
        CHECK(method == "POST");
        notion.posts << QByteArray(body.data(), int(body.size()));
        r.status = notion.internal && notion.posts.last().contains("workspace") ? 400 : notion.status;
        r.body = r.status != 200 ? std::string("{}") : pageJson(notion.posts.last().contains("Shopping") ? kNew : kText, "Shopping", "workspace");
        if (r.status == 200 && notion.posts.last().contains("Shopping"))
            notion.made = true;
    } else if (path == "/v1/search") {
        r.body = "{\"results\":[" + pageJson(kHome, "Home", "workspace") + "," + pageJson(kOther, "Trip", notion.otherIn.constData())
            + (notion.made ? "," + pageJson(kNew, "Shopping", "workspace") : std::string()) + "],\"has_more\":false}";
    } else if (path == std::string("/v1/databases/") + kBase) {
        ++notion.asked;
        r.status = notion.baseStatus;
        r.body = notion.baseStatus == 200 ? "{\"object\":\"database\",\"title\":[{\"plain_text\":\"Work\"}],\"parent\":{\"type\":\"workspace\",\"workspace\":true}}" : "{}";
    } else if (path.find(kOther) != std::string::npos && notion.unreadable) {
        r.status = notion.unreadable;
        r.body = "{}";
    } else {
        r.body = "{\"object\":\"page_markdown\",\"markdown\":\"milk\\nbread\",\"truncated\":false,\"unknown_block_ids\":[]}";
    }
    return r;
}

struct Phone {
    NotebookService remember;
    NotionStore store;
    QString log;
    NotionResult last;
    Phone() : store(&remember)
    {
        QSettings().clear();
        notion.status = 200;
        notion.made = false;
        notion.internal = false;
        notion.otherIn = QByteArray("page_id\":\"") + kHome;
        notion.baseStatus = 200;
        notion.asked = 0;
        notion.unreadable = 0;
        notion.posts.clear();
    }
    void sync()
    {
        log.clear();
        NotionJob job;
        job.token = "t";
        job.budgetMs = 60000;
        store.checkPhone(&log);
        store.fillJob(&job, &log);
        last = notionFetch(job);
        store.apply(last, &log);
    }
    QString inbox() const
    {
        foreach (const Notebook &n, remember.books)
            if (n.name() == "Notion")
                return n.id().toString();
        return QString();
    }
    QString add(const char *title, const char *text)
    {
        NotebookEntry e;
        NotebookEntryDescription d;
        d.setText(text);
        e.setTitle(title);
        e.setDescription(d);
        remember.addNotebookEntry(&e, NotebookId(inbox()));
        return e.id().toString();
    }
    QList<NotebookEntry> in(const QString &folder) const
    {
        NotebookEntryFilter f;
        f.setParentNotebookId(NotebookId(folder));
        return remember.notebookEntries(f);
    }
    int waiting() const // not sent yet
    {
        int n = 0;
        foreach (const NotebookEntry &e, in(inbox()))
            n += !e.description().text().startsWith(QString::fromUtf8("\xE2\x80\x94 Notion"));
        return n;
    }
    int count(const char *title) const
    {
        int n = 0;
        foreach (const NotebookEntry &e, remember.entries)
            n += e.title() == title;
        return n;
    }
};

static void testSent()
{
    Phone p;
    p.sync();
    CHECK(!p.inbox().isEmpty() && notion.posts.isEmpty());
    CHECK(p.last.parents.size() == 2 && p.last.parents.first() == QString(kHome) + "|Home");
    p.add("Shopping", "milk\nbread");
    p.add("", "Only a text\nmore");
    p.sync();
    CHECK(notion.posts.size() == 2 && p.waiting() == 0);
    const QByteArray sent = notion.posts.at(0) + notion.posts.at(1);
    CHECK(sent.contains("workspace") && sent.contains("Shopping") && sent.contains("milk") && sent.contains("Only a text"));
    p.sync();
    p.sync();
    CHECK(notion.posts.size() == 2 && p.count("Shopping") == 1);
    foreach (const NotebookEntry &e, p.remember.entries)
        CHECK(e.parentNotebookId().toString() == p.inbox() && e.description().text().startsWith(QString::fromUtf8("\xE2\x80\x94 Notion")));
}

static void testWhere()
{
    Phone p;
    notion.internal = true;
    p.sync();
    p.add("Shopping", "milk");
    p.add("Second", "x");
    p.sync(); // the only top-level page takes them
    CHECK(notion.posts.size() == 3 && notion.posts.at(0).contains("workspace"));
    CHECK(notion.posts.at(1).contains(kHome) && notion.posts.at(2).contains(kHome) && p.waiting() == 0);

    Phone q;
    q.sync();
    QSettings().setValue("notionParent", QString(kOther) + "|Trip");
    q.add("Shopping", "milk");
    q.sync();
    CHECK(notion.posts.size() == 1 && notion.posts.first().contains(kOther) && !q.last.needsParent);
}

static void testRefused()
{
    Phone p;
    p.sync();
    const QString id = p.add("Shopping", "milk");
    notion.status = 403; // may be allowed later
    QSettings().setValue("notionParent", QString(kHome) + "|Home");
    p.sync();
    CHECK(notion.posts.size() == 1 && p.log.contains("Insert") && p.waiting() == 1);
    notion.status = 400; // never this text
    p.sync();
    p.sync();
    CHECK(notion.posts.size() == 2 && p.waiting() == 1);
    p.remember.entries[id].m_description.setText("oat milk");
    notion.status = 200;
    p.sync();
    CHECK(notion.posts.size() == 3 && p.waiting() == 0 && p.count("Shopping") == 1);
}

static void testLostAnswer()
{
    Phone p;
    p.sync();
    p.add("Shopping", "milk\nbread");
    notion.status = 502;
    p.sync();
    CHECK(notion.posts.size() == 1 && p.waiting() == 1); // not repeated by itself
    notion.made = true; // it did arrive
    p.sync();
    CHECK(notion.posts.size() == 1 && p.waiting() == 0 && p.count("Shopping") == 1);
}

static void testKept()
{
    Phone p;
    p.sync();
    const QString file = p.add("Photo", "x");
    p.remember.entries[file].m_attachments << 1;
    const QString done = p.add("Done", "x");
    p.remember.entries[done].m_status = NotebookEntryStatus::Completed;
    p.sync();
    CHECK(notion.posts.isEmpty() && p.log.contains("attachment") && p.waiting() == 2);
    p.sync();
    CHECK(p.log.isEmpty());

    // Remember refuses the note: the page is not made again, it arrives as any other.
    Phone q;
    q.sync();
    q.add("Shopping", "milk\nbread");
    q.remember.refuseAdds = true;
    q.sync();
    q.remember.refuseAdds = false;
    q.sync();
    CHECK(notion.posts.size() == 1 && q.waiting() == 0 && q.count("Shopping") == 1);
}

static void choose(bool automatic, const char *on, const char *off)
{
    SyncChoice c;
    c.automatic = automatic;
    if (*on)
        c.on.insert(on);
    if (*off)
        c.off.insert(off);
    c.save("notion");
}

static void testChoice()
{
    // A row of a database called Work.
    Phone p;
    notion.otherIn = QByteArray("data_source_id\":\"66\",\"database_id\":\"") + kBase;
    p.sync();
    CHECK(p.count("Trip") == 1 && p.count("Home") == 1 && notion.asked == 0);
    choose(true, "", kBase);
    notion.baseStatus = 503; // no answer: nothing is deleted on a guess
    p.sync();
    CHECK(p.count("Trip") == 1 && p.last.leftOut.isEmpty());
    notion.baseStatus = 200;
    p.sync();
    CHECK(p.count("Trip") == 0 && p.count("Home") == 1 && p.log.contains("1 Notion notes taken off"));
    CHECK(p.last.roots.size() == 2 && p.last.roots.contains(QString(kBase) + "|Work"));
    const int asked = notion.asked;
    p.sync();
    CHECK(p.count("Trip") == 0 && notion.asked == asked && p.log.isEmpty()); // remembered, and not "deleted here"
    choose(true, "", "");
    p.sync();
    CHECK(p.count("Trip") == 1);

    // Only what is chosen: subpages come along, and so does what is written here.
    Phone q;
    choose(false, kHome, "");
    q.sync();
    CHECK(q.count("Trip") == 1 && q.count("Home") == 1);
    choose(false, "", kHome);
    foreach (const NotebookEntry &e, q.remember.entries)
        if (e.title() == "Trip")
            q.remember.entries[e.id().toString()].m_attachments << 1;
    q.sync();
    CHECK(q.count("Trip") == 1 && q.count("Home") == 0 && q.log.contains("stays here: Trip"));
    q.sync();
    CHECK(q.log.isEmpty());
    q.add("Shopping", "milk\nbread");
    q.sync();
    q.sync();
    CHECK(notion.posts.size() == 1 && q.count("Shopping") == 1);

    // Not shared: what is below it is the top.
    Phone r;
    notion.otherIn = QByteArray("database_id\":\"") + kBase;
    notion.baseStatus = 404;
    choose(false, kOther, "");
    r.sync();
    CHECK(r.count("Trip") == 1 && r.count("Home") == 0 && r.last.roots.contains(QString(kOther) + "|Trip"));
}

// Notes written up to 0.11.0 are in the built-in folder.
static void testBrought()
{
    Phone p;
    p.sync();
    QSettings().remove("inboxBrought/notion");
    QSettings().remove("inboxNamed/notion");
    p.remember.books[p.inbox()].m_name = "New note -> Notion";
    foreach (const NotebookEntry &e, p.remember.entries) {
        p.remember.entries[e.id().toString()].m_parent = p.remember.defaultNotesNotebook().id();
        if (e.title() == "Trip") // edited, not sent yet
            p.remember.entries[e.id().toString()].m_description.setText(e.description().text() + " here");
    }
    p.sync();
    CHECK(p.remember.entries.size() == 2 && p.in(p.inbox()).size() == 2 && p.log.contains("2 Notion notes moved"));
    CHECK(p.store.phoneEdits().size() == 1 && p.store.phoneEdits().first().title == "Trip" && notion.posts.isEmpty());
    // The user's own move is kept from then on.
    p.remember.entries.first().m_parent = p.remember.defaultNotesNotebook().id();
    p.sync();
    CHECK(p.in(p.inbox()).size() == 1 && p.remember.entries.size() == 2 && p.log.isEmpty());
}

static void testUnread()
{
    Phone p;
    notion.unreadable = 400;
    p.sync();
    CHECK(p.last.failed == 1 && p.last.unread.size() == 1 && p.last.unread.first().startsWith("Trip ("));
}

int main(int argc, char **argv)
{
    QTemporaryDir home;
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName("test");
    QCoreApplication::setApplicationName("newnotes");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, home.path());
    testSent();
    testWhere();
    testRefused();
    testLostAnswer();
    testKept();
    testBrought();
    testUnread();
    testChoice();
    return result("newnotes");
}
