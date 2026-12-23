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

// Never look the folder up by name: a synced list called "... Notes" would match too.
Notebook RememberStore::notesFolder() const
{
    return m_service->defaultNotesNotebook();
}

NotebookId RememberStore::notesFolderId() const
{
    return notesFolder().id();
}

// Remember silently ignores changes a folder does not allow, so read the entry back.
bool RememberStore::isPlaced(const NotebookEntryId &id, const NotebookId &folder, bool isNote) const
{
    const NotebookEntry e = m_service->notebookEntry(id);
    return e.isValid() && e.parentNotebookId().toString() == folder.toString()
        && (e.status() == NotebookEntryStatus::NotActionable) == isNote;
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

static void fillEntry(NotebookEntry *entry, const TtTask &task, const TtProject &project, bool isNote)
{
    QString text = task.text;
    // The notebook API has no tag setter, so tags become a searchable "#tag" line.
    if (!task.tags.isEmpty())
        text += QString(text.isEmpty() ? "#" : "\n\n#") + task.tags.join(" #");
    if (isNote)
        text += QString::fromUtf8("\n\n\xE2\x80\x94 TickTick: ") + project.name;
    NotebookEntryDescription desc;
    desc.setText(text);

    entry->setTitle(task.title);
    entry->setDescription(desc);
    if (isNote)
        entry->setStatus(NotebookEntryStatus::NotActionable);
    else
        entry->setStatus(task.completed ? NotebookEntryStatus::Completed : NotebookEntryStatus::NotCompleted);
    if (!isNote && task.due.isValid())
        entry->setDueDateTime(task.due);
    else
        entry->resetDueDateTime();
}

bool RememberStore::upsert(const TtTask &task, const TtProject &project,
                           const NotebookId &folder, int *moved, QString *log)
{
    const bool isNote = project.isNote || task.isNote;
    const QString key = "entry/" + task.id;
    const QStringList stored = m_settings.value(key).toString().split('|');

    NotebookEntry entry;
    if (stored.size() == 2)
        entry = m_service->notebookEntry(NotebookEntryId(stored.at(0)));
    const bool exists = entry.isValid();
    const bool misplaced = exists && entry.parentNotebookId().toString() != folder.toString();

    fillEntry(&entry, task, project, isNote);
    NotebookServiceResult::Type r;
    if (exists)
        r = m_service->updateNotebookEntry(entry, folder);
    else
        r = m_service->addNotebookEntry(&entry, folder);

    if (misplaced && (r != NotebookServiceResult::Success || !isPlaced(entry.id(), folder, isNote))) {
        // Remember refused the move: write a new entry, then delete the old one
        // (created by an earlier sync). Files attached on the phone would be lost.
        if (!entry.attachments().isEmpty()) {
            *log += QString::fromUtf8("Nem helyezhető át, mert csatolmánya van: %1\n").arg(task.title);
            return false;
        }
        const NotebookEntryId oldId = entry.id();
        NotebookEntry fresh;
        fillEntry(&fresh, task, project, isNote);
        if (entry.reminderTime().isValid())
            fresh.setReminderTime(entry.reminderTime());
        r = m_service->addNotebookEntry(&fresh, folder);
        if (r == NotebookServiceResult::Success) {
            entry = fresh;
            if (m_service->deleteNotebookEntry(oldId) != NotebookServiceResult::Success)
                *log += QString::fromUtf8("A régi példány nem törölhető: %1\n").arg(task.title);
        }
    }
    if (r != NotebookServiceResult::Success) {
        *log += QString("Hiba (%1) ennél: %2\n").arg(int(r)).arg(task.title);
        return false;
    }
    m_settings.setValue(key, entry.id().toString() + "|" + project.id);
    if (misplaced)
        ++*moved;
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
