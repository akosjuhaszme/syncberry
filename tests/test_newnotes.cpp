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

static const char *kNotes = "77777777-7777-7777-7777-777777777777";
static const char *kSource = "88888888-8888-8888-8888-888888888888";

static struct {
    int notes;             // databases called "Notes"
    int people;            // in the workspace, 0 = not to be told
    int inNotes;           // status for a new page there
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
    if (path == "/v1/search" && body.find("\"data_source\"") != std::string::npos) {
        r.body = "{\"results\":[";
        for (int i = 0; i < notion.notes; ++i) // the data source has another name than its database
            r.body += std::string(i ? "," : "") + "{\"object\":\"data_source\",\"id\":\"" + (i ? kBase : kSource)
                + "\",\"title\":[{\"plain_text\":\"New data source\"}],\"parent\":{\"type\":\"database_id\",\"database_id\":\"" + kNotes
                + "\"},\"database_parent\":{\"type\":\"workspace\",\"workspace\":true}}";
        r.body += "],\"has_more\":false}";
    } else if (path == std::string("/v1/databases/") + kNotes) {
        r.body = "{\"object\":\"database\",\"title\":[{\"plain_text\":\"notes\"}],\"parent\":{\"type\":\"workspace\",\"workspace\":true}}";
    } else if (path.find("/v1/users?") == 0) {
        r.status = notion.people ? 200 : 403;
        r.body = "{\"results\":[{\"type\":\"bot\"}";
        for (int i = 0; i < notion.people; ++i)
            r.body += ",{\"type\":\"person\"}";
        r.body += "],\"has_more\":false}";
    } else if (path == "/v1/pages") {
        CHECK(method == "POST");
        notion.posts << QByteArray(body.data(), int(body.size()));
        r.status = notion.internal && notion.posts.last().contains("workspace") ? 400 : notion.posts.last().contains(kSource) ? notion.inNotes : notion.status;
        r.body = r.status != 200 ? std::string("{}") : pageJson(notion.posts.last().contains("Shopping") ? kNew : kText, "Shopping", "workspace");
        if (r.status == 200 && notion.posts.last().contains("Shopping"))
            notion.made = true;
    } else if (path == "/v1/search") {
        r.body = "{\"results\":[" + pageJson(kHome, "Home", "workspace") + "," + pageJson(kOther, "Trip", notion.otherIn.constData())
            + (notion.made ? "," + pageJson(kNew, "Shopping", notion.notes ? (QByteArray("data_source_id\":\"") + kSource + "\",\"database_id\":\"" + kNotes).constData() : "workspace") : std::string()) + "],\"has_more\":false}";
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
        notion.notes = 0;
        notion.people = 1;
        notion.inNotes = 200;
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
        job.findPlace = true;
        store.checkPhone(&log);
        store.fillJob(&job, &log);
        last = notionFetch(job);
        store.apply(last, &log);
    }
    QString builtIn() const { return remember.defaultNotesNotebook().id().toString(); }
    QString inbox() const
    {
        foreach (const Notebook &n, remember.books)
            if (n.name().startsWith("Notion") && n.domain() == NotebookDomain::Notes)
                return n.id().toString();
        return builtIn();
    }
    QString add(const char *title, const char *text) { return put(inbox(), title, text); }
    QString put(const QString &folder, const char *title, const QString &text)
    {
        NotebookEntry e;
        NotebookEntryDescription d;
        d.setText(text);
        e.setStatus(NotebookEntryStatus::NotActionable);
        e.setTitle(title);
        e.setDescription(d);
        remember.addNotebookEntry(&e, NotebookId(folder));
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
            n += !linkedEntries().contains(e.id().toString());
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
    CHECK(notion.posts.isEmpty() && p.remember.books.size() == 3 && p.inbox() != p.builtIn());
    CHECK(p.last.places.size() == 3 && p.last.place == "top" && p.last.places.at(1) == QString("p:") + kHome + "|Home");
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
        CHECK(e.parentNotebookId().toString() == p.inbox() && e.status() == NotebookEntryStatus::NotActionable && !e.description().text().contains("#")
              && !e.description().text().contains("Notion"));
}

// In the built-in folder only the tag sends a note.
static void testTag()
{
    Phone p;
    p.sync();
    p.put(p.builtIn(), "Private", "not #notional, #notion_x, a#notion or #icloud");
    p.put(p.builtIn(), "Tagged", "#other");
    p.put(p.builtIn(), "", "#notion");
    p.sync();
    CHECK(notion.posts.isEmpty() && p.in(p.builtIn()).size() == 3);
    p.put(p.builtIn(), "#NOTION Shopping", "buy #notion milk\nbread");
    p.sync();
    CHECK(notion.posts.size() == 1 && p.in(p.builtIn()).size() == 4 && p.count("Shopping") == 1);
    CHECK(notion.posts.first().contains("buy milk") && !notion.posts.first().toLower().contains("#notion"));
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

// A database called "Notes".
static void testNotes()
{
    const QString place = QString("s:") + kSource;
    Phone p;
    notion.notes = 1;
    p.sync();
    CHECK(p.last.place == place && p.last.places.contains(place + "|notes") && !p.last.askPlace);
    p.add("Shopping", "milk\nbread");
    p.sync();
    CHECK(notion.posts.size() == 1 && notion.posts.first().contains("data_source_id") && notion.posts.first().contains(kSource));
    p.sync(); // it comes back as a row of the database
    p.sync();
    CHECK(notion.posts.size() == 1 && p.count("Shopping") == 1 && p.waiting() == 0 && p.last.seen.contains(kNew));

    // The answer got lost: found again in the database.
    Phone q;
    q.sync(); // makes the folder
    notion.notes = 1;
    q.add("Shopping", "milk\nbread");
    notion.inNotes = 502;
    q.sync();
    CHECK(q.waiting() == 1);
    notion.made = true;
    q.sync();
    CHECK(notion.posts.size() == 1 && q.waiting() == 0 && q.count("Shopping") == 1);

    // Others may see it, or there are two: the user is asked, the note goes where only they see it.
    for (int i = 0; i < 3; ++i) {
        Phone r;
        r.sync(); // makes the folder
        notion.notes = i == 2 ? 2 : 1;
        notion.people = i == 2 ? 1 : 2 * i;
        r.add("Shopping", "milk");
        r.sync();
        CHECK(r.last.askPlace && r.last.place == "top" && notion.posts.size() == 1 && notion.posts.first().contains("workspace"));
    }

    // It takes no pages: not the user's choice, so another place is used.
    Phone s;
    s.sync(); // makes the folder
    notion.notes = 1;
    notion.inNotes = 400;
    s.add("Shopping", "milk");
    s.sync();
    CHECK(notion.posts.size() == 2 && notion.posts.last().contains("workspace") && s.waiting() == 0);

    // The user's own choice counts, also if it is gone.
    Phone t;
    t.sync(); // makes the folder
    notion.notes = 1;
    QSettings().setValue("notionParent", "top|Top");
    t.add("Shopping", "milk");
    t.sync();
    CHECK(notion.posts.size() == 1 && notion.posts.first().contains("workspace") && !t.last.askPlace);
    QSettings().setValue("notionParent", place + "|notes");
    notion.inNotes = 404;
    t.add("Second", "x");
    t.add("Third", "x");
    t.sync();
    CHECK(notion.posts.size() == 2 && t.last.needsParent && t.waiting() == 2 && t.log.contains("gone"));
    notion.inNotes = 200;
    t.sync();
    CHECK(notion.posts.size() == 4 && !t.last.needsParent); // the fake one gives both the same id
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
    p.sync();
    CHECK(notion.posts.isEmpty() && p.log.contains("attachment") && p.waiting() == 1);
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

// 0.12.0 had the notes in a folder for tasks.
static QString asIn012(Phone *p)
{
    const QString folder = p->inbox();
    p->remember.books[folder].m_domain = NotebookDomain::Tasks;
    QSettings().setValue("inboxBrought/notion", true);
    foreach (const NotebookEntry &e, p->remember.entries) {
        NotebookEntry &m = p->remember.entries[e.id().toString()];
        m.m_status = NotebookEntryStatus::NotCompleted;
        if (e.title() == "Trip") // edited, not sent yet
            m.m_description.setText(e.description().text() + " here");
    }
    return folder;
}

static void testMoved(bool onlyTaskFolders)
{
    Phone p;
    p.sync();
    const QString old = asIn012(&p);
    const QString lost = p.put(old, "Shopping", "milk\nbread"); // sent, but the answer got lost
    QVariantMap state;
    state.insert("created", ttFormatDate(p.remember.entries[lost].m_created));
    state.insert("uuid", "U");
    state.insert("tried", QDateTime::currentDateTime().addSecs(-60));
    QSettings().setValue("notionNew/" + lost, state);
    notion.made = true;
    p.put(old, "Written there", "new");
    p.remember.entries[p.put(old, "Ticked off", "x")].m_status = NotebookEntryStatus::Completed;
    const QString file = p.put(old, "Photo", "x");
    p.remember.entries[file].m_attachments << 1;
    p.remember.onlyTaskFolders = onlyTaskFolders;

    // Remember takes no notes: all stays as it is.
    p.remember.refuseAdds = true;
    NotionJob job;
    p.log.clear();
    p.store.checkPhone(&p.log);
    p.store.fillJob(&job, &p.log);
    CHECK(p.in(old).size() == 6 && job.fresh.isEmpty() && job.known.size() == 2);
    CHECK(p.log.contains("made no folder") == onlyTaskFolders && (p.inbox() == p.builtIn()) == onlyTaskFolders);
    p.remember.refuseAdds = false;

    p.log.clear();
    p.store.checkPhone(&p.log);
    p.store.fillJob(&job, &p.log);
    CHECK(p.in(old).size() == 1 && p.remember.entries.size() == 6 && p.log.contains("2 Notion notes moved"));
    CHECK(p.in(p.inbox()).size() == (onlyTaskFolders ? 5 : 4) && !p.log.contains("made no folder"));
    CHECK(p.store.phoneEdits().size() == 1 && p.store.phoneEdits().first().title == "Trip" && job.known.size() == 2);
    CHECK(job.fresh.size() == 2);
    foreach (const NewNote &n, job.fresh)
        CHECK(n.title == "Shopping" ? n.uuid == "U" && n.tried.isValid() && n.text == "milk\nbread" : n.title == "Written there" && n.text == "new");
    p.sync();
    CHECK(notion.posts.size() == 1 && notion.posts.first().contains("Written there")); // not a second Shopping
    CHECK(p.count("Shopping") == 1 && p.count("Trip") == 1 && p.count("Ticked off") == 1 && QSettings().contains("notionEntry/" + QString(kOther)));
    foreach (const NotebookEntry &e, p.in(p.inbox()))
        CHECK(e.status() == NotebookEntryStatus::NotActionable);
    // The last one is gone, and so is the folder.
    p.remember.entries.remove(file);
    p.sync();
    CHECK(p.remember.books.size() == (onlyTaskFolders ? 2 : 3) && !p.remember.books.contains(old) && p.log.contains("removed"));
    p.sync();
    CHECK(p.log.isEmpty() && notion.posts.size() == 1 && p.remember.entries.size() == 5);

    // An update of the phone or the app may make the folder possible after all.
    p.remember.onlyTaskFolders = false;
    QSettings().remove("inboxNone/notion");
    p.sync();
    p.sync();
    CHECK(p.inbox() != p.builtIn() && p.in(p.builtIn()).size() == 1 && p.count("Trip") == 1 && notion.posts.size() == 1);
    // The user's own move is kept from then on.
    const QString moved = p.in(p.inbox()).first().id().toString();
    p.remember.entries[moved].m_parent = NotebookId(p.builtIn());
    p.sync();
    CHECK(p.in(p.builtIn()).size() == 2 && p.remember.entries.size() == 5 && p.log.isEmpty() && notion.posts.size() == 1);
}

static const char *kMark = "\xE2\x80\x94 Notion\n\n";

// As 0.14.0 left it on the phone: the name was refused, the notes have a line that names Notion.
static void testNameAndMark()
{
    Phone p;
    p.remember.refusedName = "Notion";
    p.sync();
    CHECK(p.remember.notebook(NotebookId(p.inbox())).name() == "Notion Notes" && p.store.folderName() == "Notion Notes");
    CHECK(p.log.contains("Notion: error 1") && p.in(p.inbox()).size() == 2);
    foreach (const NotebookEntry &e, p.remember.entries) {
        NotebookEntry &m = p.remember.entries[e.id().toString()];
        m.m_description.setText(QString::fromUtf8(kMark) + e.description().text() + (e.title() == "Trip" ? " here" : ""));
        m.m_parent = NotebookId(p.builtIn());
    }
    p.remember.books.remove(p.inbox());
    QSettings().remove("inbox/notion");
    QSettings().remove("inboxBrought/notion");
    NotionJob job;
    p.store.checkPhone(&p.log);
    p.store.fillJob(&job, &p.log);
    CHECK(p.in(p.inbox()).size() == 2 && p.in(p.builtIn()).isEmpty() && job.fresh.isEmpty());
    CHECK(p.store.phoneEdits().size() == 1 && p.store.phoneEdits().first().title == "Trip");
    foreach (const NotebookEntry &e, p.remember.entries) {
        CHECK(!e.description().text().contains("Notion"));
        p.remember.entries[e.id().toString()].m_description.setText(QString::fromUtf8(kMark) + e.description().text());
    }
    p.store.checkPhone(&p.log); // already in the folder
    CHECK(p.store.phoneEdits().size() == 1 && p.remember.entries.size() == 2);
    foreach (const NotebookEntry &e, p.remember.entries)
        CHECK(!e.description().text().contains("Notion"));
}

// Without the line, other things must tell that a note is not a new one.
static void testNotNew()
{
    Phone p;
    p.sync();
    QString trip, home;
    foreach (const NotebookEntry &e, p.remember.entries)
        (e.title() == "Trip" ? trip : home) = e.id().toString();
    // Changed here, deleted there.
    p.remember.entries[trip].m_description.setText("mine");
    NotionResult gone;
    gone.trashed << kOther;
    p.store.apply(gone, &p.log);
    CHECK(p.remember.entries.contains(trip) && !QSettings().contains("notionEntry/" + QString(kOther)));
    // Killed after a note was added, before it was linked.
    NoteInbox inbox(&p.remember, "notion", "Notion");
    inbox.adding("Home", p.remember.entries[home].description().text());
    QSettings().remove("notionEntry/" + QString(kHome));
    QSettings().remove("notionBase/" + QString(kHome));
    NotionJob job;
    p.store.fillJob(&job, &p.log);
    CHECK(job.fresh.isEmpty() && p.count("Home") == 0 && p.count("Trip") == 1);
    p.sync();
    CHECK(p.count("Home") == 1 && notion.posts.isEmpty());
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
    testTag();
    testWhere();
    testNotes();
    testRefused();
    testLostAnswer();
    testKept();
    testNameAndMark();
    testNotNew();
    testMoved(false);
    testMoved(true);
    testUnread();
    testChoice();
    return result("newnotes");
}
