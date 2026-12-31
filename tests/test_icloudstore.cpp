// SPDX-License-Identifier: MIT
// iCloud items written into a fake Remember (tests/mock/bb/pim/notebook).
#include "IcloudStore.h"
#include "RememberStore.h"
#include "check.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QTemporaryDir>

using namespace bb::pim::notebook;

QString rememberPlainText(const NotebookEntry &entry) { return entry.description().text(); }

static IcItem reminder(const char *record, const char *list, const char *title)
{
    IcItem i;
    i.record = QString("Reminder/") + record;
    i.list = QString("List/") + list;
    i.title = title;
    i.text = "text";
    i.stamp = "s1";
    return i;
}

struct Phone {
    NotebookService remember;
    IcloudStore store;
    QString log;
    Phone() : store(&remember) { QSettings().clear(); }
    int sync(const IcItem &item)
    {
        IcResult r;
        r.lists.insert("List/L1", "Home");
        r.lists.insert("List/L2", "Work");
        r.items << item;
        log.clear();
        store.checkPhone(&log);
        return store.apply(r, &log);
    }
    QString folderOf(const char *title) const
    {
        foreach (const NotebookEntry &e, remember.entries)
            if (e.title() == title)
                return remember.notebook(e.parentNotebookId()).name();
        return QString();
    }
};

static void testMove()
{
    Phone p;
    IcItem milk = reminder("A", "L1", "Milk");
    milk.due = QDateTime(QDate(2026, 12, 30), QTime(9, 0));
    CHECK(p.sync(milk) == 0 && p.sync(reminder("B", "L1", "Bread")) == 0);
    CHECK(p.remember.entries.size() == 2 && p.folderOf("Milk") == "iCloud: Home");

    milk.list = "List/L2";
    milk.stamp = "s2";
    CHECK(p.sync(milk) == 0);
    CHECK(p.remember.entries.size() == 2 && p.folderOf("Milk") == "iCloud: Work" && p.folderOf("Bread") == "iCloud: Home");
    CHECK(p.log.contains("Moved to another folder, as in iCloud: Milk"));
    // Nothing more to do next time, and the entry is still the same reminder.
    const QMap<QString, NotebookEntry> before = p.remember.entries;
    CHECK(p.sync(milk) == 0 && p.log.isEmpty() && p.remember.entries.keys() == before.keys());
    milk.title = "Oat milk";
    CHECK(p.sync(milk) == 0);
    CHECK(p.remember.entries.size() == 2 && p.folderOf("Oat milk") == "iCloud: Work");
    milk.gone = true;
    CHECK(p.sync(milk) == 0 && p.remember.entries.size() == 1);
}

static void testMoveKeepsEdits()
{
    Phone p;
    IcItem a = reminder("A", "L1", "Milk");
    CHECK(p.sync(a) == 0);
    NotebookEntry e = p.remember.entries.values().first();
    NotebookEntryDescription d;
    d.setText("edited here");
    e.setDescription(d);
    e.setStatus(NotebookEntryStatus::Completed);
    e.setReminderTime(QDateTime(QDate(2026, 12, 30), QTime(8, 0)));
    p.remember.updateNotebookEntry(e, e.parentNotebookId());
    a.list = "List/L2";
    CHECK(p.sync(a) == 0 && p.remember.entries.size() == 1);
    e = p.remember.entries.values().first();
    CHECK(p.folderOf("Milk") == "iCloud: Work" && e.description().text() == "edited here");
    CHECK(e.status() == NotebookEntryStatus::Completed && e.reminderTime().isValid());
    CHECK(p.store.editedHere() == 1); // still known as an edit made here
}

static void testNoMove()
{
    // The user's own move is kept, also when the lists change later.
    Phone p;
    IcItem a = reminder("A", "L1", "Milk");
    CHECK(p.sync(a) == 0);
    NotebookEntry &e = p.remember.entries.first();
    e.m_parent = p.remember.defaultNotebook().id();
    a.list = "List/L2";
    CHECK(p.sync(a) == 0 && p.remember.entries.first().parentNotebookId().toString() == "1");

    // With attachments it stays, and that is said once.
    Phone q;
    a = reminder("A", "L1", "Milk");
    CHECK(q.sync(a) == 0);
    q.remember.entries.first().m_attachments << 1;
    a.list = "List/L2";
    CHECK(q.sync(a) == 0 && q.folderOf("Milk") == "iCloud: Home" && q.log.contains("attachments"));
    CHECK(q.sync(a) == 0 && q.log.isEmpty());

    // If Remember refuses the new entry, the old one stays and the next sync tries again.
    Phone r;
    a = reminder("A", "L1", "Milk");
    CHECK(r.sync(a) == 0 && r.sync(reminder("B", "L2", "Bread")) == 0);
    a.list = "List/L2";
    r.remember.refuseAdds = true;
    CHECK(r.sync(a) == 1 && r.folderOf("Milk") == "iCloud: Home" && r.remember.entries.size() == 2);
    r.remember.refuseAdds = false;
    CHECK(r.sync(a) == 0 && r.folderOf("Milk") == "iCloud: Work" && r.remember.entries.size() == 2);
}

static void testUpgrade()
{
    // An entry written before 0.8.3 does not know its list: only its folder tells.
    Phone p;
    IcItem a = reminder("A", "L1", "Milk");
    CHECK(p.sync(a) == 0);
    QSettings s;
    QVariantMap base = s.value("icBase/Reminder_A").toMap();
    CHECK(base.value("list").toString() == "List_L1");
    base.remove("list");
    s.setValue("icBase/Reminder_A", base);
    CHECK(p.sync(a) == 0 && p.log.isEmpty() && p.remember.entries.size() == 1);
    base = s.value("icBase/Reminder_A").toMap();
    base.remove("list");
    s.setValue("icBase/Reminder_A", base);
    a.list = "List/L2";
    CHECK(p.sync(a) == 0 && p.folderOf("Milk") == "iCloud: Work" && p.remember.entries.size() == 1);
}

static void testNewNote()
{
    Phone p;
    p.sync(reminder("A", "L1", "Milk"));
    IcJob job;
    job.notes = true;
    p.store.fillJob(&job, &p.log);
    NotebookEntry e;
    NotebookEntryDescription d;
    d.setText("line one\nline two");
    e.setTitle("Plan");
    e.setDescription(d);
    p.remember.addNotebookEntry(&e, NotebookId(QSettings().value("inbox/icloud").toString()));
    p.store.fillJob(&job, &p.log);
    CHECK(job.fresh.size() == 1 && job.fresh.first().uuid.size() == 36 && !job.fresh.first().tried.isValid());
    const QString uuid = job.fresh.first().uuid;
    p.store.fillJob(&job, &p.log); // as after a lost answer: the same name again
    CHECK(job.fresh.size() == 1 && job.fresh.first().uuid == uuid && job.fresh.first().tried.isValid());

    IcResult r;
    NewNoteResult made;
    made.note = job.fresh.first();
    made.remote = uuid;
    made.stamp = "5";
    r.created << made;
    CHECK(p.store.apply(r, &p.log) == 0 && p.remember.entries.size() == 2 && p.folderOf("Plan") == "iCloud Notes");
    // The same text coming back from Apple changes nothing.
    IcItem back;
    back.record = uuid;
    back.isNote = true;
    back.title = "Plan";
    back.text = "line one\nline two";
    back.stamp = "6";
    CHECK(p.sync(back) == 0 && p.log.isEmpty() && p.remember.entries.size() == 2);
    back.text = "changed";
    back.stamp = "7";
    CHECK(p.sync(back) == 0 && p.remember.entries.size() == 2);

    // 0.12.0 had the notes in a folder for tasks.
    const NotebookId old(QSettings().value("inbox/icloud").toString());
    p.remember.books[old.toString()].m_domain = NotebookDomain::Tasks;
    foreach (const NotebookEntry &n, p.remember.entries)
        if (n.title() == "Plan")
            p.remember.entries[n.id().toString()].m_status = NotebookEntryStatus::Completed;
    p.store.fillJob(&job, &p.log);
    CHECK(p.remember.entries.size() == 2 && job.fresh.isEmpty() && p.store.editedHere() == 0 && !p.remember.notebook(old).isValid());
    CHECK(p.folderOf("Plan") == "iCloud Notes");

    // Up to 0.14.0 the notes began with a line that named iCloud, also in what is remembered of them.
    QString plan;
    foreach (const NotebookEntry &n, p.remember.entries)
        if (n.title() == "Plan")
            plan = n.id().toString();
    const QString marked = QString::fromUtf8("\xE2\x80\x94 iCloud\n\nchanged");
    const QString hash = QString::fromLatin1(QCryptographicHash::hash((QString("Plan") + QChar(0x1f) + marked.simplified()).toUtf8(), QCryptographicHash::Sha1).toHex());
    CHECK(p.remember.entries[plan].description().text() == "changed");
    for (int edited = 0; edited < 2; ++edited) {
        p.remember.entries[plan].m_description.setText(marked + (edited ? " here" : ""));
        const QString key = "icBase/" + QString(uuid).replace('/', '_');
        QVariantMap b = QSettings().value(key).toMap();
        b.insert("hash", hash);
        b.insert("source", hash + "||0");
        QSettings().setValue(key, b);
        back.stamp = QString("7%1").arg(edited);
        CHECK(p.sync(back) == 0 && p.remember.entries.size() == 2 && p.store.editedHere() == edited);
        CHECK(p.remember.entries[plan].description().text() == (edited ? "changed here" : "changed"));
    }
    p.remember.entries[plan].m_description.setText("changed");
    QVariantMap b = QSettings().value("icBase/" + uuid).toMap();
    b.insert("hash", b.value("source").toString().section('|', 0, 0));
    QSettings().setValue("icBase/" + uuid, b);
    back.text = "changed again";
    back.stamp = "8";
    CHECK(p.sync(back) == 0 && p.remember.entries.size() == 2);
    foreach (const NotebookEntry &n, p.remember.entries)
        CHECK(n.title() != "Plan" || (n.status() == NotebookEntryStatus::NotActionable && n.description().text() == "changed again"));
}

static void testChoice()
{
    Phone p;
    p.sync(reminder("A", "L1", "Milk"));
    p.sync(reminder("B", "L2", "Report"));
    p.sync(reminder("C", "L2", "Edited"));
    foreach (const NotebookEntry &e, p.remember.entries)
        if (e.title() == "Edited")
            p.remember.entries[e.id().toString()].m_description.setText("here");
    SyncChoice c;
    c.off.insert("List/L2");
    c.save("icloud");
    IcJob job;
    job.notes = false;
    p.log.clear();
    p.store.fillJob(&job, &p.log);
    CHECK(p.folderOf("Milk") == "iCloud: Home" && p.folderOf("Report").isEmpty() && p.folderOf("Edited") == "iCloud: Work");
    CHECK(job.known.size() == 1 && job.skip.isEmpty() && !job.lists.allows("List/L2") && p.log.contains("1 iCloud entries taken off"));
    // Moved to the unwanted list in iCloud.
    IcItem moved = reminder("A", "L2", "Milk");
    moved.stamp = "s2";
    CHECK(p.sync(moved) == 0 && p.remember.entries.size() == 1);
    // Wanted again: the edited one is still the same reminder, and its folder was kept.
    SyncChoice().save("icloud");
    p.sync(reminder("C", "L2", "Edited"));
    p.sync(reminder("B", "L2", "Report"));
    CHECK(p.remember.entries.size() == 2 && p.folderOf("Report") == "iCloud: Work");
}

int main(int argc, char **argv)
{
    QTemporaryDir home;
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName("test");
    QCoreApplication::setApplicationName("icloudstore");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, home.path());
    testMove();
    testMoveKeepsEdits();
    testNoMove();
    testUpgrade();
    testNewNote();
    testChoice();
    return result("icloudstore");
}
