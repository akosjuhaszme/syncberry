// SPDX-License-Identifier: MIT
#include "RememberStore.h"

#include <bb/pim/notebook/Notebook>
#include <bb/pim/notebook/NotebookEntry>
#include <bb/pim/notebook/NotebookEntryDescription>
#include <bb/pim/notebook/NotebookEntryFilter>

using namespace bb::pim::notebook;

static const char *kFolderPrefix = "TickTick: ";

RememberStore::RememberStore(NotebookService *service)
    : m_service(service)
{
}

Notebook RememberStore::notesFolder() const
{
    const QList<Notebook> books = m_service->notebooks();
    for (int i = 0; i < books.size(); ++i)
        if (books.at(i).name().contains(QLatin1String("Notes")) && books.at(i).allowAddNotebookEntry())
            return books.at(i);
    return Notebook();
}

NotebookId RememberStore::folderFor(const TtProject &project, QString *log)
{
    if (project.isNote)
        return notesFolder().id();

    const QString key = "folder/" + project.id;
    const QString wanted = QString::fromUtf8(kFolderPrefix) + project.name;
    const QString stored = m_settings.value(key).toString();
    if (!stored.isEmpty()) {
        Notebook nb = m_service->notebook(NotebookId(stored));
        if (nb.isValid()) {
            if (nb.name() != wanted) {
                nb.setName(wanted);
                m_service->updateNotebook(nb);
            }
            return nb.id();
        }
    }
    Notebook nb;
    nb.setName(wanted);
    const NotebookServiceResult::Type r =
        m_service->addNotebook(&nb, m_service->defaultNotebook().id().accountKey());
    if (r != NotebookServiceResult::Success) {
        *log += QString("Nem sikerült mappát létrehozni: %1 (hiba %2)\n").arg(wanted).arg(int(r));
        return NotebookId();
    }
    m_settings.setValue(key, nb.id().toString());
    *log += "Új mappa: " + wanted + "\n";
    return nb.id();
}

bool RememberStore::upsert(const TtTask &task, const TtProject &project,
                           const NotebookId &folder, QString *log)
{
    const QString key = "entry/" + task.id;
    const QStringList stored = m_settings.value(key).toString().split('|');

    NotebookEntry entry;
    if (stored.size() == 2)
        entry = m_service->notebookEntry(NotebookEntryId(stored.at(0)));
    const bool exists = entry.isValid();

    QString text = task.text;
    if (project.isNote)
        text += QString::fromUtf8("\n\n\xE2\x80\x94 TickTick: ") + project.name;
    NotebookEntryDescription desc;
    desc.setText(text);

    entry.setTitle(task.title);
    entry.setDescription(desc);
    if (project.isNote) {
        entry.setStatus(NotebookEntryStatus::NotActionable);
        entry.resetDueDateTime();
    } else {
        entry.setStatus(task.completed ? NotebookEntryStatus::Completed : NotebookEntryStatus::NotCompleted);
        if (task.due.isValid())
            entry.setDueDateTime(task.due);
        else
            entry.resetDueDateTime();
    }

    NotebookServiceResult::Type r;
    if (exists)
        r = m_service->updateNotebookEntry(entry, folder);
    else
        r = m_service->addNotebookEntry(&entry, folder);
    if (r != NotebookServiceResult::Success) {
        *log += QString("Hiba (%1) ennél: %2\n").arg(int(r)).arg(task.title);
        return false;
    }
    m_settings.setValue(key, entry.id().toString() + "|" + project.id);
    return true;
}

int RememberStore::completeMissing(const QSet<QString> &fetchedProjects, const QSet<QString> &seenTasks)
{
    int count = 0;
    m_settings.beginGroup("entry");
    const QStringList keys = m_settings.childKeys();
    m_settings.endGroup();
    for (int i = 0; i < keys.size(); ++i) {
        if (seenTasks.contains(keys.at(i)))
            continue;
        const QStringList v = m_settings.value("entry/" + keys.at(i)).toString().split('|');
        if (v.size() != 2 || !fetchedProjects.contains(v.at(1)))
            continue;
        const NotebookEntry e = m_service->notebookEntry(NotebookEntryId(v.at(0)));
        if (!e.isValid()) {
            m_settings.remove("entry/" + keys.at(i));
            continue;
        }
        if (e.status() == NotebookEntryStatus::NotCompleted) {
            m_service->setNotebookEntryStatus(e.id(), NotebookEntryStatus::Completed);
            ++count;
        }
    }
    return count;
}

void RememberStore::removeSpikeFolder(QString *log)
{
    const QList<Notebook> books = m_service->notebooks();
    for (int i = 0; i < books.size(); ++i) {
        if (books.at(i).name() != QLatin1String("Remember Sync teszt"))
            continue;
        NotebookEntryFilter f;
        f.setParentNotebookId(books.at(i).id());
        const QList<NotebookEntry> entries = m_service->notebookEntries(f);
        for (int j = 0; j < entries.size(); ++j)
            m_service->deleteNotebookEntry(entries.at(j).id());
        const NotebookServiceResult::Type r = m_service->deleteNotebook(books.at(i).id());
        *log += QString("Próbamappa törlése (%1 bejegyzés): %2\n")
                    .arg(entries.size()).arg(r == NotebookServiceResult::Success ? "kész" : "nem sikerült");
    }
    // The spike also wrote one note into the built-in Notes folder.
    const Notebook notes = notesFolder();
    if (notes.isValid()) {
        NotebookEntryFilter f;
        f.setParentNotebookId(notes.id());
        const QList<NotebookEntry> entries = m_service->notebookEntries(f);
        for (int j = 0; j < entries.size(); ++j)
            if (entries.at(j).title().startsWith(QString::fromUtf8("Teszt jegyzet (Notes mappa)")))
                m_service->deleteNotebookEntry(entries.at(j).id());
    }
}

int RememberStore::mappedCount() const
{
    QSettings s;
    s.beginGroup("entry");
    return s.childKeys().size();
}
