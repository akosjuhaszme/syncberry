// SPDX-License-Identifier: MIT
#include "NotebookTester.h"

#include <QDateTime>
#include <QStringList>
#include <bb/system/Clipboard>
#include <bb/pim/notebook/Notebook>
#include <bb/pim/notebook/NotebookEntry>
#include <bb/pim/notebook/NotebookEntryDescription>
#include <bb/pim/notebook/NotebookEntryFilter>

using namespace bb::pim::notebook;

static const char *kTestNotebookName = "Remember Sync teszt";

static QString resultName(NotebookServiceResult::Type r)
{
    switch (r) {
    case NotebookServiceResult::Success: return "Success";
    case NotebookServiceResult::InternalError: return "InternalError";
    case NotebookServiceResult::InaccessibleAccount: return "InaccessibleAccount";
    case NotebookServiceResult::NonExistentNotebook: return "NonExistentNotebook";
    case NotebookServiceResult::NonExistentNotebookEntry: return "NonExistentNotebookEntry";
    case NotebookServiceResult::ParentNotebookNotAllowed: return "ParentNotebookNotAllowed";
    case NotebookServiceResult::OperationNotAllowed: return "OperationNotAllowed";
    default: break;
    }
    return QString::number(int(r));
}

static QString statusName(NotebookEntryStatus::Type s)
{
    switch (s) {
    case NotebookEntryStatus::NotActionable: return "jegyzet";
    case NotebookEntryStatus::NotCompleted: return "nyitott";
    case NotebookEntryStatus::Completed: return "kész";
    }
    return QString::number(int(s));
}

NotebookTester::NotebookTester(QObject *parent)
    : QObject(parent), m_service(new NotebookService(this))
{
    connect(m_service, SIGNAL(notebookEntriesAdded(QList<bb::pim::notebook::NotebookEntryId>)),
            this, SLOT(onEntriesAdded(QList<bb::pim::notebook::NotebookEntryId>)));
    connect(m_service, SIGNAL(notebookEntriesUpdated(QList<bb::pim::notebook::NotebookEntryId>)),
            this, SLOT(onEntriesUpdated(QList<bb::pim::notebook::NotebookEntryId>)));
    connect(m_service, SIGNAL(notebookEntriesDeleted(QList<bb::pim::notebook::NotebookEntryId>)),
            this, SLOT(onEntriesDeleted(QList<bb::pim::notebook::NotebookEntryId>)));
    connect(m_service, SIGNAL(notebookEntriesChanged(bb::pim::notebook::SourceRevision)),
            this, SLOT(onEntriesChanged(bb::pim::notebook::SourceRevision)));
    append("Kész. Nyomd meg sorban: 1, 2, majd módosíts valamit a Remember-ben és nézd a naplót.");
}

void NotebookTester::append(const QString &line)
{
    m_log += QDateTime::currentDateTime().toString("hh:mm:ss ") + line + "\n";
    emit logChanged();
}

void NotebookTester::listNotebooks()
{
    const Notebook def = m_service->defaultNotebook();
    append(QString("Alapértelmezett mappa: '%1' id=%2").arg(def.name(), def.id().toString()));
    const QList<Notebook> books = m_service->notebooks();
    append(QString("Mappák száma: %1").arg(books.size()));
    for (int i = 0; i < books.size(); ++i) {
        const Notebook &b = books.at(i);
        NotebookEntryFilter f;
        f.setParentNotebookId(b.id());
        append(QString(" - '%1' id=%2 fiók=%3 csakolvasható=%4 írható=%5 bejegyzés=%6")
                   .arg(b.name(), b.id().toString())
                   .arg(b.id().accountKey())
                   .arg(b.isReadOnly() ? "igen" : "nem")
                   .arg(b.allowAddNotebookEntry() ? "igen" : "nem")
                   .arg(m_service->notebookEntryCount(f)));
    }
}

void NotebookTester::createTestData()
{
    // Reuse the test notebook if an earlier run created it.
    Notebook target;
    const QList<Notebook> books = m_service->notebooks();
    for (int i = 0; i < books.size(); ++i)
        if (books.at(i).name() == QLatin1String(kTestNotebookName))
            target = books.at(i);

    if (!target.isValid()) {
        Notebook nb;
        nb.setName(kTestNotebookName);
        const bb::pim::account::AccountKey account = m_service->defaultNotebook().id().accountKey();
        const NotebookServiceResult::Type r = m_service->addNotebook(&nb, account);
        append(QString("addNotebook('%1', fiók=%2): %3, új id=%4")
                   .arg(kTestNotebookName).arg(account).arg(resultName(r), nb.id().toString()));
        if (r == NotebookServiceResult::Success)
            target = nb;
        else {
            target = m_service->defaultNotebook();
            append("Nem sikerült saját mappa, az alapértelmezettbe írok.");
        }
    } else {
        append(QString("Meglévő tesztmappa: id=%1").arg(target.id().toString()));
    }

    NotebookEntry task;
    task.setTitle("Teszt feladat " + QDateTime::currentDateTime().toString("MM.dd hh:mm"));
    NotebookEntryDescription taskDesc;
    taskDesc.setText("Ezt a Remember teszt app hozta létre (TickTick-szinkron próba).");
    task.setDescription(taskDesc);
    task.setStatus(NotebookEntryStatus::NotCompleted);
    task.setDueDateTime(QDateTime::currentDateTime().addDays(1));
    task.setReminderTime(QDateTime::currentDateTime().addSecs(3600));
    NotebookServiceResult::Type r = m_service->addNotebookEntry(&task, target.id());
    append(QString("Feladat írása: %1, id=%2").arg(resultName(r), task.id().toString()));

    NotebookEntry note;
    note.setTitle("Teszt jegyzet " + QDateTime::currentDateTime().toString("MM.dd hh:mm"));
    NotebookEntryDescription noteDesc;
    noteDesc.setText("Notion-szinkron próba.\nMásodik sor, ékezetek: árvíztűrő tükörfúrógép.");
    note.setDescription(noteDesc);
    note.setStatus(NotebookEntryStatus::NotActionable);
    r = m_service->addNotebookEntry(&note, target.id());
    append(QString("Jegyzet írása: %1, id=%2").arg(resultName(r), note.id().toString()));

    // Notes: the status set before adding was read back as "open" in the first run.
    // Try (a) forcing it after adding, (b) writing into the built-in Notes folder.
    r = m_service->setNotebookEntryStatus(note.id(), NotebookEntryStatus::NotActionable);
    append(QString("Jegyzet státusz utólag 'jegyzet'-re: %1 -> most: %2")
               .arg(resultName(r), statusName(m_service->notebookEntry(note.id()).status())));
    Notebook notesBook;
    for (int i = 0; i < books.size(); ++i)
        if (books.at(i).name().contains(QLatin1String("Notes")))
            notesBook = books.at(i);
    if (notesBook.isValid()) {
        NotebookEntry note2;
        note2.setTitle("Teszt jegyzet (Notes mappa) " + QDateTime::currentDateTime().toString("MM.dd hh:mm"));
        NotebookEntryDescription d2;
        d2.setText("Gyári jegyzetmappába írva. Ékezetek: árvíztűrő tükörfúrógép.");
        note2.setDescription(d2);
        note2.setStatus(NotebookEntryStatus::NotActionable);
        r = m_service->addNotebookEntry(&note2, notesBook.id());
        append(QString("Jegyzet a '%1' mappába: %2, id=%3 -> státusz: %4")
                   .arg(notesBook.name(), resultName(r), note2.id().toString(),
                        statusName(m_service->notebookEntry(note2.id()).status())));
    }

    // Read back what the database stored.
    NotebookEntryFilter f;
    f.setParentNotebookId(target.id());
    const QList<NotebookEntry> entries = m_service->notebookEntries(f);
    append(QString("Visszaolvasva a tesztmappából: %1 bejegyzés").arg(entries.size()));
    for (int i = 0; i < entries.size(); ++i) {
        const NotebookEntry &e = entries.at(i);
        append(QString(" - [%1] '%2' határidő=%3 módosítva=%4")
                   .arg(statusName(e.status()), e.title(),
                        e.dueDateTime().toString(Qt::ISODate),
                        e.lastModifiedDateTime().toString(Qt::ISODate)));
    }
}

void NotebookTester::showRevision()
{
    SourceRevision rev = 0;
    const QList<NotebookEntry> all = m_service->notebookEntries(&rev);
    append(QString("Összes bejegyzés: %1, adatbázis-revízió: %2").arg(all.size()).arg(rev));
}

void NotebookTester::copyLog()
{
    bb::system::Clipboard clipboard;
    clipboard.clear();
    clipboard.insert("text/plain", m_log.toUtf8());
    append("Napló a vágólapon.");
}

static QString ids(const QList<NotebookEntryId> &list)
{
    QStringList out;
    for (int i = 0; i < list.size(); ++i)
        out << list.at(i).toString();
    return out.join(", ");
}

void NotebookTester::onEntriesAdded(const QList<NotebookEntryId> &list)
{
    append("JEL: hozzáadva " + ids(list));
}

void NotebookTester::onEntriesUpdated(const QList<NotebookEntryId> &list)
{
    append("JEL: módosítva " + ids(list));
    for (int i = 0; i < list.size(); ++i) {
        const NotebookEntry e = m_service->notebookEntry(list.at(i));
        append(QString("   '%1' most: %2").arg(e.title(), statusName(e.status())));
    }
}

void NotebookTester::onEntriesDeleted(const QList<NotebookEntryId> &list)
{
    append("JEL: törölve " + ids(list));
}

void NotebookTester::onEntriesChanged(SourceRevision revision)
{
    append(QString("JEL: változás, revízió=%1").arg(revision));
}
