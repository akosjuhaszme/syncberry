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

static QString entryText(const TtTask &task, const TtProject &project, bool isNote)
{
    QString text = task.text;
    // The notebook API has no tag setter, so tags become a searchable "#tag" line.
    if (!task.tags.isEmpty())
        text += QString(text.isEmpty() ? "#" : "\n\n#") + task.tags.join(" #");
    if (isNote)
        text += QString::fromUtf8("\n\n\xE2\x80\x94 TickTick: ") + project.name;
    return text;
}

static bool sameText(const NotebookEntry &entry, const QString &title, const QString &text)
{
    return entry.title().simplified() == title.simplified()
        && entry.description().plainText().simplified() == text.simplified();
}

// Deletes an entry SyncBerry wrote. An entry that is already gone counts as deleted.
bool RememberStore::removeEntry(const NotebookEntryId &id, QString *log)
{
    const NotebookEntry e = m_service->notebookEntry(id);
    if (!e.isValid())
        return true;
    const NotebookServiceResult::Type r = m_service->deleteNotebookEntry(id);
    if (r == NotebookServiceResult::Success || !m_service->notebookEntry(id).isValid())
        return true;
    *log += QString::fromUtf8("A régi példány nem törölhető (hiba %1, mappa %2): %3\n")
                .arg(int(r)).arg(e.parentNotebookId().toString(), e.title());
    return false;
}

QSet<QString> RememberStore::mappedEntryIds()
{
    QSet<QString> ids;
    m_settings.beginGroup("entry");
    const QStringList keys = m_settings.childKeys();
    for (int i = 0; i < keys.size(); ++i)
        ids.insert(m_settings.value(keys.at(i)).toString().section('|', 0, 0));
    m_settings.endGroup();
    return ids;
}

static void fillEntry(NotebookEntry *entry, const TtTask &task, const TtProject &project, bool isNote)
{
    NotebookEntryDescription desc;
    desc.setText(entryText(task, project, isNote));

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
                           const NotebookId &folder, int *added, int *moved, QString *log)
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

    const NotebookEntryId oldId = entry.id();
    bool placed = !misplaced || (r == NotebookServiceResult::Success && isPlaced(oldId, folder, isNote));
    if (!placed && !m_service->notebookEntry(oldId).isValid()) {
        // The move gave the entry a new id: find it instead of writing a second one.
        const QSet<QString> mapped = mappedEntryIds();
        NotebookEntryFilter f;
        f.setParentNotebookId(folder);
        const QList<NotebookEntry> inFolder = m_service->notebookEntries(f);
        for (int i = 0; i < inFolder.size() && !placed; ++i) {
            const NotebookEntry e = m_service->notebookEntry(inFolder.at(i).id());
            if (e.isValid() && !mapped.contains(e.id().toString())
                    && sameText(e, task.title, entryText(task, project, isNote))) {
                entry = e;
                r = NotebookServiceResult::Success;
                placed = true;
            }
        }
    }
    // Recreate an entry at most once per folder, so that a folder id that reads
    // back differently can never produce a new copy at every sync.
    const QString recreatedKey = "recreated/" + task.id;
    if (!placed && m_settings.value(recreatedKey).toString() != folder.toString()) {
        // Remember refused the move: write a new entry, then delete the old one
        // (created by an earlier sync). Files attached on the phone would be lost.
        if (!entry.attachments().isEmpty()) {
            *log += QString::fromUtf8("Nem helyezhető át, mert csatolmánya van: %1\n").arg(task.title);
            return false;
        }
        NotebookEntry fresh;
        fillEntry(&fresh, task, project, isNote);
        if (entry.reminderTime().isValid())
            fresh.setReminderTime(entry.reminderTime());
        r = m_service->addNotebookEntry(&fresh, folder);
        if (r == NotebookServiceResult::Success) {
            entry = fresh;
            placed = true;
            m_settings.setValue(recreatedKey, folder.toString());
            if (!removeEntry(oldId, log))
                m_settings.setValue("stale/" + task.id, oldId.toString()); // retried in cleanLeftovers()
        }
    }
    if (r != NotebookServiceResult::Success) {
        *log += QString("Hiba (%1) ennél: %2\n").arg(int(r)).arg(task.title);
        return false;
    }
    m_settings.setValue(key, entry.id().toString() + "|" + project.id);
    if (!exists)
        ++*added;
    if (misplaced && placed)
        ++*moved;
    return true;
}

int RememberStore::cleanLeftovers(const QList<TtTask> &tasks, const TtProject &project,
                                  const NotebookId &taskFolder, QString *log)
{
    int deleted = 0;
    const QSet<QString> mapped = mappedEntryIds();
    QSet<QString> skip = mapped; // in use, or already tried below
    QMultiHash<QString, int> notesByTitle;
    for (int i = 0; i < tasks.size(); ++i) {
        const QString staleKey = "stale/" + tasks.at(i).id;
        const QString stale = m_settings.value(staleKey).toString();
        if (!stale.isEmpty() && !mapped.contains(stale)) {
            skip.insert(stale);
            if (removeEntry(NotebookEntryId(stale), log)) {
                m_settings.remove(staleKey);
                ++deleted;
            }
        }
        if (project.isNote || tasks.at(i).isNote)
            notesByTitle.insert(tasks.at(i).title.simplified(), i);
    }
    if (notesByTitle.isEmpty())
        return deleted;

    QList<NotebookId> folders;
    folders << notesFolder().id();
    if (!project.isNote && taskFolder.toString() != folders.at(0).toString())
        folders << taskFolder;
    for (int k = 0; k < folders.size(); ++k) {
        const bool inTaskFolder = k == 1;
        int unsure = 0;
        NotebookEntryFilter f;
        f.setParentNotebookId(folders.at(k));
        const QList<NotebookEntry> entries = m_service->notebookEntries(f);
        for (int i = 0; i < entries.size(); ++i) {
            const QList<int> candidates = notesByTitle.values(entries.at(i).title().simplified());
            if (candidates.isEmpty() || skip.contains(entries.at(i).id().toString()))
                continue;
            const NotebookEntry e = m_service->notebookEntry(entries.at(i).id());
            bool ours = false;
            for (int c = 0; c < candidates.size() && !ours; ++c) {
                const TtTask &t = tasks.at(candidates.at(c));
                // The note form ends with the "TickTick: <list>" line. Up to 0.1.3 the
                // task folder got the bare text; an empty one would prove nothing.
                ours = sameText(e, t.title, entryText(t, project, true))
                    || (inTaskFolder && !t.text.simplified().isEmpty() && sameText(e, t.title, t.text));
            }
            if (ours && e.attachments().isEmpty()) {
                if (removeEntry(e.id(), log))
                    ++deleted;
            } else if (inTaskFolder || e.description().plainText().contains(QString::fromUtf8("\xE2\x80\x94 TickTick: "))) {
                ++unsure;
            }
        }
        if (unsure)
            *log += QString::fromUtf8("%1 azonos című, de eltérő bejegyzés maradt itt: %2\n")
                        .arg(unsure).arg(m_service->notebook(folders.at(k)).name());
    }
    return deleted;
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
