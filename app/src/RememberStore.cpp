// SPDX-License-Identifier: MIT
#include "RememberStore.h"

#include <QRegExp>
#include <bb/pim/notebook/Notebook>
#include <bb/pim/notebook/NotebookEntry>
#include <bb/pim/notebook/NotebookEntryDescription>
#include <bb/pim/notebook/NotebookEntryFilter>

using namespace bb::pim::notebook;

static const char *kFolderPrefix = "TickTick: ";
static const char *kCopySuffix = " (phone version)";
// Value of "hidden/<task id>" for a task to be deleted in TickTick; other values: leave it there.
static const char *kDelete = "delete";

RememberStore::RememberStore(NotebookService *service)
    : m_service(service)
{
    if (!m_settings.contains("newSince"))
        m_settings.setValue("newSince", QDateTime::currentDateTime());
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
        *log += QString("Could not create the folder: %1 (error %2)\n").arg(wanted).arg(int(r));
        return NotebookId();
    }
    m_settings.setValue(key, nb.id().toString());
    *log += "New folder: " + wanted + "\n";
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

QString rememberPlainText(const NotebookEntry &entry)
{
    const NotebookEntryDescription d = entry.description();
    if (d.type() != NotebookEntryDescription::HTML)
        return d.plainText();
    const QString text = ttHtmlToText(d.text());
    if (!text.isEmpty())
        return text;
    // Fall back to the API's own conversion, unless that is only the style sheet.
    const QString plain = d.plainText();
    const QString word = plain.simplified().section(' ', 0, 0);
    QString markup = d.text();
    QRegExp style("<style.*</style>", Qt::CaseInsensitive);
    style.setMinimal(true);
    markup.remove(style);
    return !word.isEmpty() && markup.contains(word) ? plain : QString();
}

// How the text of an entry about to be sent was read, without the text itself.
static QString textInfo(const NotebookEntry &entry)
{
    const NotebookEntryDescription d = entry.description();
    const bool html = d.type() == NotebookEntryDescription::HTML;
    const int read = rememberPlainText(entry).size();
    QString s = QString::fromUtf8("Text on the phone: %1 characters (%2: %3, plain: %4): %5\n")
                    .arg(read).arg(html ? "HTML" : "not HTML").arg(d.text().size()).arg(d.plainText().size()).arg(entry.title());
    if (html && !read)
        s += QString::fromUtf8("Structure: ") + ttHtmlSkeleton(d.text()).left(400) + "\n";
    return s;
}

static bool sameText(const NotebookEntry &entry, const QString &title, const QString &text)
{
    return entry.title().simplified() == title.simplified()
        && rememberPlainText(entry).simplified() == text.simplified();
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
    *log += QString::fromUtf8("The old copy cannot be deleted (error %1, folder %2): %3\n")
                .arg(int(r)).arg(e.parentNotebookId().toString(), e.title());
    return false;
}

QSet<QString> RememberStore::mappedEntryIds() const
{
    QSet<QString> ids;
    QSettings s;
    static const char *const groups[] = { "entry", "notionEntry", "icEntry" }; // see NotionStore, IcloudStore
    for (int g = 0; g < 3; ++g) {
        s.beginGroup(groups[g]);
        const QStringList keys = s.childKeys();
        for (int i = 0; i < keys.size(); ++i)
            ids.insert(s.value(keys.at(i)).toString().section('|', 0, 0));
        s.endGroup();
    }
    return ids;
}

static EntryData dataOf(const TtTask &task, const TtProject &project, bool isNote)
{
    EntryData d;
    d.title = task.title;
    d.text = entryText(task, project, isNote);
    if (!isNote)
        d.due = task.due;
    d.completed = !isNote && task.completed;
    return d;
}

static EntryData dataOf(const NotebookEntry &entry)
{
    EntryData d;
    d.title = entry.title();
    d.text = rememberPlainText(entry);
    d.due = entry.dueDateTime();
    d.completed = entry.status() == NotebookEntryStatus::Completed;
    return d;
}

static bool sameContent(const EntryData &a, const EntryData &b)
{
    return a.title.simplified() == b.title.simplified() && a.text.simplified() == b.text.simplified()
        && ttFormatDate(a.due) == ttFormatDate(b.due);
}

static void fillEntry(NotebookEntry *entry, const EntryData &data, bool isNote)
{
    NotebookEntryDescription desc;
    desc.setText(data.text);

    entry->setTitle(data.title);
    entry->setDescription(desc);
    if (isNote)
        entry->setStatus(NotebookEntryStatus::NotActionable);
    else
        entry->setStatus(data.completed ? NotebookEntryStatus::Completed : NotebookEntryStatus::NotCompleted);
    if (data.due.isValid())
        entry->setDueDateTime(data.due);
    else
        entry->resetDueDateTime();
}

// The base is what Remember returned right after SyncBerry last wrote the entry,
// plus the fingerprint of the TickTick version it was written from.
QVariantMap RememberStore::base(const QString &taskId) const
{
    return m_settings.value("base/" + taskId).toMap();
}

static EntryData dataOf(const QVariantMap &base)
{
    EntryData d;
    d.title = base.value("title").toString();
    d.text = base.value("text").toString();
    d.due = ttParseDate(base.value("due").toString());
    d.completed = base.value("completed").toBool();
    return d;
}

void RememberStore::saveBase(const QString &taskId, const EntryData &phone, const QString &fingerprint)
{
    QVariantMap m;
    const QVariant created = base(taskId).value("created");
    if (created.isValid())
        m.insert("created", created);
    m.insert("title", phone.title);
    m.insert("text", phone.text);
    m.insert("due", ttFormatDate(phone.due));
    m.insert("completed", phone.completed);
    m.insert("tt", fingerprint);
    m.insert("v", 2); // 0.2.0 stored the API's own plain text
    m_settings.setValue("base/" + taskId, m);
}

void RememberStore::saveCreated(const QString &taskId, const NotebookEntry &entry)
{
    QVariantMap m = base(taskId);
    const QString created = ttFormatDate(entry.creationDateTime());
    if (!entry.isValid() || m.isEmpty() || m.value("created").toString() == created)
        return;
    m.insert("created", created);
    m_settings.setValue("base/" + taskId, m);
}

// Keeps the list, so that missingTasks() can still forget the task.
// unsure: the entry may not have been deleted by the user.
void RememberStore::unlink(const QString &taskId, bool unsure)
{
    if (unsure)
        m_settings.setValue("unsure/" + taskId, true);
    const QString project = m_settings.value("entry/" + taskId).toString().section('|', 1);
    m_settings.setValue("entry/" + taskId, "|" + project);
}

// An entry belongs to one task only: whoever had its id before had an entry that is gone.
void RememberStore::link(const QString &taskId, const QString &entryId, const QString &projectId)
{
    m_settings.beginGroup("entry");
    const QStringList keys = m_settings.childKeys();
    m_settings.endGroup();
    for (int i = 0; i < keys.size(); ++i)
        if (keys.at(i) != taskId && m_settings.value("entry/" + keys.at(i)).toString().section('|', 0, 0) == entryId)
            unlink(keys.at(i), true);
    m_settings.remove("unsure/" + taskId);
    m_settings.setValue("entry/" + taskId, entryId + "|" + projectId);
}

// True if the entry was made at another time than the one SyncBerry knew and shares nothing with it.
static bool isOtherEntry(const NotebookEntry &entry, const QVariantMap &base)
{
    const QString created = base.value("created").toString();
    if (created.isEmpty() || created == ttFormatDate(entry.creationDateTime()))
        return false;
    const EntryData now = dataOf(entry), last = dataOf(base);
    const QString title = now.title.simplified(), text = now.text.simplified();
    return (title.isEmpty() || title != last.title.simplified())
        && (text.isEmpty() || text != last.text.simplified());
}

void RememberStore::unlinkReused(QString *log)
{
    m_settings.beginGroup("entry");
    const QStringList keys = m_settings.childKeys();
    m_settings.endGroup();
    QSet<QString> used;
    for (int i = 0; i < keys.size(); ++i) {
        const QString id = m_settings.value("entry/" + keys.at(i)).toString().section('|', 0, 0);
        if (id.isEmpty())
            continue;
        const NotebookEntry e = m_service->notebookEntry(NotebookEntryId(id));
        if (!e.isValid() || m_settings.contains("hidden/" + keys.at(i))) {
            unlink(keys.at(i), false); // the id is free, any other entry may get it during this sync
            continue;
        }
        if (used.contains(id) || isOtherEntry(e, base(keys.at(i)))) {
            unlink(keys.at(i), true);
            *log += QString::fromUtf8("Entry of another TickTick task, unlinked: %1\n").arg(e.title());
        } else {
            used.insert(id);
        }
    }
}

// Moving an entry to another folder gives it a new id. Looks for it by content.
NotebookEntry RememberStore::findMoved(const QVariantMap &base)
{
    const EntryData wanted = dataOf(base);
    if (wanted.title.simplified().isEmpty() && wanted.text.simplified().isEmpty())
        return NotebookEntry();
    const QSet<QString> mapped = mappedEntryIds();
    QList<NotebookId> folders;
    folders << notesFolder().id();
    m_settings.beginGroup("folder");
    const QStringList keys = m_settings.childKeys();
    for (int i = 0; i < keys.size(); ++i)
        folders << NotebookId(m_settings.value(keys.at(i)).toString());
    m_settings.endGroup();
    for (int k = 0; k < folders.size(); ++k) {
        NotebookEntryFilter f;
        f.setParentNotebookId(folders.at(k));
        const QList<NotebookEntry> entries = m_service->notebookEntries(f);
        for (int i = 0; i < entries.size(); ++i) {
            if (mapped.contains(entries.at(i).id().toString()))
                continue;
            const NotebookEntry e = m_service->notebookEntry(entries.at(i).id());
            if (e.isValid() && sameText(e, wanted.title, wanted.text))
                return e;
        }
    }
    return NotebookEntry();
}

// The line entryText() ends a note with.
static QString withoutFooter(const QString &text)
{
    const int at = text.lastIndexOf(QString::fromUtf8("\xE2\x80\x94 TickTick: "));
    return at >= 0 && text.indexOf('\n', at) < 0 ? text.left(at) : text;
}

static QString cleaned(QString text)
{
    text.replace(QChar(0x00A0), QLatin1Char(' '));
    text.replace(QChar(0x2028), QLatin1Char('\n')).replace(QChar(0x2029), QLatin1Char('\n'));
    text.replace("\r\n", "\n");
    while (!text.isEmpty() && text.at(text.size() - 1).isSpace())
        text.chop(1);
    return text;
}

QStringList RememberStore::collectEdit(const EntryData &phone, const EntryData &last, const TtTask &task,
                                       bool isNote, TtChange *c) const
{
    QStringList refused;
    const bool title = phone.title.simplified() != last.title.simplified();
    const bool due = !isNote && ttFormatDate(phone.due) != ttFormatDate(last.due);
    bool body = false, tags = false;
    QString newBody;
    QStringList newTags;
    if (phone.text.simplified() != last.text.simplified()) {
        QString text = cleaned(isNote ? withoutFooter(phone.text) : phone.text), ignored;
        QStringList ownTags;
        ttSplitTags(task.text, &ignored, &ownTags);
        if (ownTags.isEmpty()) {
            ttSplitTags(text, &newBody, &newTags);
        } else {
            // The text itself ends with a line of #words: only cut off exactly the line SyncBerry added.
            const QString added = "#" + task.tags.join(" #");
            newBody = text;
            newTags = task.tags;
            if (!task.tags.isEmpty() && text.endsWith(added))
                newBody = cleaned(text.left(text.size() - added.size()));
            else if (!task.tags.isEmpty())
                refused << QString::fromUtf8("text");
        }
        body = newBody.simplified() != task.text.simplified();
        tags = newTags.join(" ") != task.tags.join(" ");
        // All line breaks gone means that Remember changed the text, not the user.
        const bool flattened = task.text.count('\n') > 1 && !newBody.isEmpty() && !newBody.contains('\n');
        if (refused.isEmpty() && body && (!task.textEditable || flattened))
            refused << QString::fromUtf8("text");
        else if (tags && !m_writable.contains("tags"))
            refused << QString::fromUtf8("tags");
        if (!refused.isEmpty())
            body = tags = false;
    }
    if (title && phone.title.simplified().isEmpty())
        refused << QString::fromUtf8("title");
    if (due && (task.repeating || (!phone.due.isValid() && !m_writable.contains("cleardue"))))
        refused << QString::fromUtf8("due date");
    if (!m_writable.contains("edit") || (task.hasItems && !m_writable.contains("checklist")))
        return QStringList(QString::fromUtf8("editing"));

    c->setTitle = title && !phone.title.simplified().isEmpty();
    c->title = phone.title.simplified();
    c->setText = body;
    c->text = newBody;
    c->setDue = due && !refused.contains(QString::fromUtf8("due date"));
    c->due = phone.due;
    c->setTags = tags;
    for (int i = 0; i < newTags.size(); ++i) {
        const int known = task.tags.indexOf(newTags.at(i));
        c->tags << (known >= 0 ? task.rawTags.at(known) : newTags.at(i));
    }
    c->phoneTitle = phone.title;
    c->phoneText = phone.text;
    c->phoneDue = phone.due;
    return refused;
}

bool RememberStore::saveCopy(const EntryData &phone, bool isNote, const NotebookId &folder, QString *log)
{
    EntryData copy = phone;
    copy.title += QString::fromUtf8(kCopySuffix);
    NotebookEntry entry;
    fillEntry(&entry, copy, isNote);
    const NotebookServiceResult::Type r = m_service->addNotebookEntry(&entry, folder);
    if (r == NotebookServiceResult::Success)
        *log += QString::fromUtf8("Changed on both sides, the phone's version was kept as a copy: %1\n").arg(phone.title);
    else
        *log += QString::fromUtf8("Changed on both sides and copying failed (error %1), so it was not overwritten: %2\n")
                    .arg(int(r)).arg(phone.title);
    return r == NotebookServiceResult::Success;
}

bool RememberStore::upsert(const TtTask &task, const TtProject &project,
                           const NotebookId &folder, PhoneChanges *changes, QString *log)
{
    const bool isNote = project.isNote || task.isNote;
    const QString key = "entry/" + task.id;
    if (!m_settings.contains(key)) {
        const QString entryId = entryBeingCreated(task);
        if (!entryId.isEmpty()) {
            link(task.id, entryId, project.id);
            m_settings.remove("creating/" + entryId);
        }
    }
    if (!task.timeZone.isEmpty())
        m_settings.setValue("timeZone", task.timeZone);
    const QStringList stored = m_settings.value(key).toString().split('|');

    const QString hiddenKey = "hidden/" + task.id;
    if (m_settings.contains(hiddenKey) && m_settings.value(hiddenKey).toString() != QLatin1String(kDelete))
        return true; // deleted on the phone only

    NotebookEntry entry;
    if (stored.size() == 2)
        entry = m_service->notebookEntry(NotebookEntryId(stored.at(0)));
    QVariantMap known = base(task.id);
    if (stored.size() == 2 && !entry.isValid() && !known.isEmpty()) {
        entry = findMoved(known);
        if (entry.isValid()) {
            m_settings.remove(hiddenKey);
            link(task.id, entry.id().toString(), project.id);
        } else if (hasLookalike(known)) {
            m_settings.setValue(hiddenKey, true);
            unlink(task.id, false);
            ++changes->deleted;
            *log += QString::fromUtf8("There is a similar entry on the phone, so it stays in TickTick: %1\n").arg(task.title);
            return true;
        } else if (known.value("tt").toString() == ttFingerprint(task)) {
            m_settings.setValue(hiddenKey, QString(kDelete));
            TtChange c = deletion(task.id, task.projectId, task.title);
            c.expected = known.value("tt").toString();
            c.ask = c.ask || task.repeating;
            changes->toSend << c;
            return true;
        } else {
            *log += QString::fromUtf8("Deleted on the phone but changed in TickTick meanwhile, so it was brought back: %1\n").arg(task.title);
            forget(task.id);
            known.clear();
        }
    }
    if (entry.isValid() && !known.isEmpty() && !known.contains("v")) {
        // An entry nobody touched since 0.2.0 must not look edited just because the text is read differently.
        EntryData now = dataOf(entry), old = now;
        old.text = entry.description().plainText();
        const EntryData last = dataOf(known);
        if (sameContent(old, last)) {
            now.completed = last.completed;
            saveBase(task.id, now, known.value("tt").toString());
            known = base(task.id);
        }
    }
    saveCreated(task.id, entry);
    const bool exists = entry.isValid();
    const bool misplaced = exists && entry.parentNotebookId().toString() != folder.toString();

    EntryData data = dataOf(task, project, isNote);
    const QString fingerprint = ttFingerprint(task);
    bool phoneWins = false;
    if (exists && !known.isEmpty()) {
        const EntryData phone = dataOf(entry);
        const EntryData last = dataOf(known);
        const bool edited = !sameContent(phone, last);
        const bool ticked = !isNote && phone.completed && !last.completed;
        if (known.value("tt").toString() == fingerprint) {
            TtChange c;
            if (edited) {
                *log += textInfo(entry);
                const QStringList refused = collectEdit(phone, last, task, isNote, &c);
                if (!refused.isEmpty()) {
                    ++changes->kept;
                    *log += QString::fromUtf8("Stays on the phone only (%1): %2\n").arg(refused.join(", "), phone.title);
                }
            }
            c.complete = ticked && !task.completed && !task.repeating;
            if (ticked && !task.completed && task.repeating) {
                ++changes->kept;
                *log += QString::fromUtf8("Repeating task, complete it in TickTick: %1\n").arg(task.title);
            }
            if (c.isEdit() || c.complete) {
                c.taskId = task.id;
                c.projectId = task.projectId;
                c.label = task.title.simplified().isEmpty()
                    ? QString::fromUtf8("(untitled until now) ") + phone.title : task.title;
                c.expected = fingerprint;
                changes->toSend << c;
            }
            if (!misplaced)
                return true;
            phoneWins = edited || phone.completed != last.completed;
            if (phoneWins)
                data = phone;
        } else {
            if (edited && !sameContent(phone, data)) {
                if (!saveCopy(phone, isNote, folder, log))
                    return false;
                // Never copy the same edit twice, even if the write below fails.
                saveBase(task.id, phone, known.value("tt").toString());
            }
            if (ticked && !task.completed)
                *log += QString::fromUtf8("Completed on the phone but changed in TickTick meanwhile, so it stays open: %1\n").arg(task.title);
        }
    }

    fillEntry(&entry, data, isNote);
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
                    && sameText(e, data.title, data.text)) {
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
            *log += QString::fromUtf8("Cannot be moved because it has attachments: %1\n").arg(task.title);
            return false;
        }
        NotebookEntry fresh;
        fillEntry(&fresh, data, isNote);
        if (entry.reminderTime().isValid())
            fresh.setReminderTime(entry.reminderTime());
        const bool oldExists = m_service->notebookEntry(oldId).isValid(); // if not, the new one may get its id
        r = m_service->addNotebookEntry(&fresh, folder);
        if (r == NotebookServiceResult::Success) {
            entry = fresh;
            placed = true;
            m_settings.setValue(recreatedKey, folder.toString());
            if (oldExists && !removeEntry(oldId, log))
                m_settings.setValue("stale/" + task.id, oldId.toString()); // retried in cleanLeftovers()
        }
    }
    if (r != NotebookServiceResult::Success) {
        *log += QString("Error (%1) at: %2\n").arg(int(r)).arg(task.title);
        return false;
    }
    link(task.id, entry.id().toString(), project.id);
    const NotebookEntry written = m_service->notebookEntry(entry.id());
    if (!phoneWins && written.isValid())
        saveBase(task.id, dataOf(written), fingerprint);
    saveCreated(task.id, written);
    if (misplaced && placed)
        ++changes->moved;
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
            *log += QString::fromUtf8("%1 entries with the same title but other content were left in: %2\n")
                        .arg(unsure).arg(m_service->notebook(folders.at(k)).name());
    }
    return deleted;
}

TtChange RememberStore::deletion(const QString &taskId, const QString &projectId, const QString &title) const
{
    const QVariantMap b = base(taskId);
    TtChange c;
    c.taskId = taskId;
    c.projectId = projectId;
    c.label = title.simplified().isEmpty() ? QString::fromUtf8("(untitled)") : title;
    c.remove = true;
    c.ask = m_settings.contains("unsure/" + taskId)
        || (b.value("title").toString().simplified().isEmpty() && b.value("text").toString().simplified().isEmpty());
    return c;
}

bool RememberStore::hasLookalike(const QVariantMap &base) const
{
    const QString title = base.value("title").toString().simplified();
    const QString text = base.value("text").toString().simplified();
    const QSet<QString> mapped = mappedEntryIds();
    const QList<Notebook> books = m_service->notebooks();
    for (int k = 0; k < books.size(); ++k) {
        NotebookEntryFilter f;
        f.setParentNotebookId(books.at(k).id());
        const QList<NotebookEntry> entries = m_service->notebookEntries(f);
        for (int i = 0; i < entries.size(); ++i) {
            if (mapped.contains(entries.at(i).id().toString()))
                continue;
            const NotebookEntry e = m_service->notebookEntry(entries.at(i).id());
            if (e.isValid() && ((!title.isEmpty() && e.title().simplified() == title)
                                || (!text.isEmpty() && rememberPlainText(e).simplified() == text)))
                return true;
        }
    }
    return false;
}

bool RememberStore::isReachable() const
{
    return !m_service->notebooks().isEmpty() && notesFolder().isValid();
}

void RememberStore::forget(const QString &taskId)
{
    static const char *const groups[] = { "entry/", "base/", "hidden/", "unsure/" };
    for (size_t i = 0; i < sizeof groups / sizeof groups[0]; ++i)
        m_settings.remove(groups[i] + taskId);
}

QStringList RememberStore::missingTasks(const QSet<QString> &fetchedProjects, const QSet<QString> &seenTasks,
                                        PhoneChanges *changes, const QSet<QString> &knownProjects,
                                        QSet<QString> *goneLists)
{
    QStringList out;
    m_settings.beginGroup("entry");
    const QStringList keys = m_settings.childKeys();
    m_settings.endGroup();
    for (int i = 0; i < keys.size(); ++i) {
        const QString &id = keys.at(i);
        if (seenTasks.contains(id))
            continue;
        const QStringList v = m_settings.value("entry/" + id).toString().split('|');
        if (v.size() == 2 && goneLists && !fetchedProjects.contains(v.at(1)) && !knownProjects.contains(v.at(1))
                && !v.at(1).startsWith("inbox") && !m_settings.contains("hidden/" + id)) {
            const NotebookEntry e = m_service->notebookEntry(NotebookEntryId(v.at(0)));
            if (e.isValid() && e.status() != NotebookEntryStatus::Completed) {
                out << id + "|" + v.at(1);
                goneLists->insert(v.at(1));
            }
            continue;
        }
        if (v.size() != 2 || !fetchedProjects.contains(v.at(1)))
            continue;
        if (m_settings.contains("hidden/" + id)) {
            forget(id); // gone on both sides, or completed in TickTick after it was deleted here
            continue;
        }
        const QVariantMap known = base(id);
        const bool done = known.value("completed").toBool() || known.value("tt").toString() == QLatin1String("done");
        NotebookEntry e = m_service->notebookEntry(NotebookEntryId(v.at(0)));
        if (!e.isValid() && !known.isEmpty()) {
            e = findMoved(known);
            if (e.isValid())
                link(id, e.id().toString(), v.at(1));
        }
        if (e.isValid()) {
            if (e.status() != NotebookEntryStatus::Completed && !done)
                out << id + "|" + v.at(1);
            else
                completionSent(id);
        } else if (done && !hasLookalike(known)) {
            changes->toSend << deletion(id, v.at(1), known.value("title").toString());
        } else {
            forget(id);
        }
    }
    return out;
}

QString RememberStore::titleOf(const QString &taskId) const
{
    const NotebookEntry e = m_service->notebookEntry(
        NotebookEntryId(m_settings.value("entry/" + taskId).toString().section('|', 0, 0)));
    const QString title = (e.isValid() ? e.title() : base(taskId).value("title").toString()).simplified();
    return title.isEmpty() ? QString("(untitled)") : title;
}

QString RememberStore::describe(const QString &taskId) const
{
    const NotebookEntry e = m_service->notebookEntry(
        NotebookEntryId(m_settings.value("entry/" + taskId).toString().section('|', 0, 0)));
    if (!e.isValid())
        return titleOf(taskId);
    const bool isNote = e.status() == NotebookEntryStatus::NotActionable;
    return titleOf(taskId) + " (" + (isNote ? QString("note") : m_service->notebook(e.parentNotebookId()).name()) + ")";
}

void RememberStore::completeEntry(const QString &taskId)
{
    const NotebookEntry e = m_service->notebookEntry(
        NotebookEntryId(m_settings.value("entry/" + taskId).toString().section('|', 0, 0)));
    if (e.isValid() && e.status() == NotebookEntryStatus::NotCompleted)
        m_service->setNotebookEntryStatus(e.id(), NotebookEntryStatus::Completed);
    completionSent(taskId);
}

bool RememberStore::deleteEntry(const QString &taskId, QString *log)
{
    const NotebookEntry e = m_service->notebookEntry(
        NotebookEntryId(m_settings.value("entry/" + taskId).toString().section('|', 0, 0)));
    if (e.isValid() && !sameContent(dataOf(e), dataOf(base(taskId)))) {
        *log += QString::fromUtf8("Deleted in TickTick but edited on the phone meanwhile, so it stays here: %1\n").arg(e.title());
        forget(taskId);
        return false;
    }
    if (e.isValid() && !e.attachments().isEmpty()) {
        *log += QString::fromUtf8("Deleted in TickTick but it has attachments on the phone, so it was only marked completed: %1\n").arg(e.title());
        completeEntry(taskId);
        return false;
    }
    const QString title = e.title();
    if (e.isValid() && !removeEntry(e.id(), log))
        return false;
    *log += QString::fromUtf8("Deleted in TickTick, deleted from the phone too: %1\n").arg(title);
    forget(taskId);
    return true;
}

// The real id of the inbox starts with "inbox", but it is not in the list of lists.
static QString choiceId(const QString &project)
{
    return project.startsWith("inbox") ? QString("inbox") : project;
}

void RememberStore::leaveOut(const SyncChoice &choice, QString *log)
{
    int count = 0;
    m_settings.beginGroup("entry");
    const QStringList tasks = m_settings.childKeys();
    m_settings.endGroup();
    for (int i = 0; i < tasks.size(); ++i) {
        const QStringList v = m_settings.value("entry/" + tasks.at(i)).toString().split('|');
        if (v.size() != 2 || choice.allows(choiceId(v.at(1))))
            continue;
        const NotebookEntry e = m_service->notebookEntry(NotebookEntryId(v.at(0)));
        if (!e.isValid())
            continue;
        if (!sameContent(dataOf(e), dataOf(base(tasks.at(i)))) || !e.attachments().isEmpty()) {
            *log += QString("No longer chosen, but changed on the phone, so it stays here: %1\n").arg(e.title());
            continue; // still linked, in case the list is chosen again
        }
        if (!removeEntry(e.id(), log))
            continue;
        forget(tasks.at(i));
        ++count;
    }
    m_settings.beginGroup("folder");
    const QStringList folders = m_settings.childKeys();
    m_settings.endGroup();
    for (int i = 0; i < folders.size(); ++i)
        if (!choice.allows(choiceId(folders.at(i))))
            removeEmptyFolder(m_service, "folder/" + folders.at(i));
    if (count)
        *log += QString("%1 TickTick entries taken off the phone, because their list is not chosen. They stay in TickTick.\n").arg(count);
}

void RememberStore::collectNew(const QString &projectId, const NotebookId &folder, PhoneChanges *changes, QString *log) const
{
    const QSet<QString> mapped = mappedEntryIds();
    QSettings s;
    QSet<QString> stale; // old copies cleanLeftovers() could not delete yet
    s.beginGroup("stale");
    const QStringList keys = s.childKeys();
    for (int i = 0; i < keys.size(); ++i)
        stale.insert(s.value(keys.at(i)).toString());
    s.endGroup();

    NotebookEntryFilter f;
    f.setParentNotebookId(folder);
    const QList<NotebookEntry> entries = m_service->notebookEntries(f);
    for (int i = 0; i < entries.size(); ++i) {
        const QString id = entries.at(i).id().toString();
        if (mapped.contains(id) || stale.contains(id))
            continue;
        const NotebookEntry e = m_service->notebookEntry(entries.at(i).id());
        const EntryData phone = dataOf(e);
        const QString title = phone.title.simplified();
        if (!e.isValid() || e.status() != NotebookEntryStatus::NotCompleted || title.isEmpty()
                || title.endsWith(QString::fromUtf8(kCopySuffix)))
            continue;
        TtChange c;
        c.entryId = id;
        c.projectId = projectId;
        c.older = e.creationDateTime() < s.value("newSince").toDateTime();
        c.timeZone = s.value("timeZone").toString();
        c.label = c.title = title;
        ttSplitTags(cleaned(phone.text), &c.text, &c.tags);
        c.due = phone.due;
        c.phoneTitle = phone.title;
        c.phoneText = phone.text;
        c.phoneDue = phone.due;
        changes->toSend << c;
        *log += textInfo(e);
    }
}

void RememberStore::aboutToCreate(const TtChange &c)
{
    QStringList v;
    v << c.projectId << c.title;
    m_settings.setValue("creating/" + c.entryId, v);
    m_settings.sync();
}

QString RememberStore::entryBeingCreated(const TtTask &task) const
{
    QSettings s;
    s.beginGroup("creating");
    const QStringList ids = s.childKeys();
    for (int i = 0; i < ids.size(); ++i) {
        const QStringList v = s.value(ids.at(i)).toStringList();
        if (v.size() == 2 && v.at(0) == task.projectId && v.at(1) == task.title.simplified()
                && m_service->notebookEntry(NotebookEntryId(ids.at(i))).isValid())
            return ids.at(i);
    }
    return QString();
}

void RememberStore::created(const TtChange &c, const QString &taskId, const QString &fingerprint)
{
    EntryData d;
    d.title = c.phoneTitle;
    d.text = c.phoneText;
    d.due = c.phoneDue;
    link(taskId, c.entryId, c.projectId);
    saveBase(taskId, d, fingerprint);
    saveCreated(taskId, m_service->notebookEntry(NotebookEntryId(c.entryId)));
    m_settings.remove("creating/" + c.entryId);
}

void RememberStore::createRejected(const TtChange &c)
{
    m_settings.remove("creating/" + c.entryId);
}

void RememberStore::editSent(const TtChange &c, const QString &fingerprint)
{
    EntryData d = dataOf(base(c.taskId));
    if (c.setTitle)
        d.title = c.phoneTitle;
    if (c.setText || c.setTags)
        d.text = c.phoneText;
    if (c.setDue)
        d.due = c.phoneDue;
    saveBase(c.taskId, d, fingerprint);
}

void RememberStore::completionSent(const QString &taskId)
{
    QVariantMap m = base(taskId);
    if (m.isEmpty())
        return;
    m.insert("completed", true);
    // Matches no TickTick version, so a task reopened there opens here again.
    m.insert("tt", "done");
    m_settings.setValue("base/" + taskId, m);
}

int RememberStore::restoreDeleted()
{
    m_settings.beginGroup("hidden");
    const QStringList ids = m_settings.childKeys();
    m_settings.endGroup();
    for (int i = 0; i < ids.size(); ++i)
        forget(ids.at(i));
    return ids.size();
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
        *log += QString("Test folder deleted (%1 entries): %2\n")
                    .arg(entries.size()).arg(r == NotebookServiceResult::Success ? "done" : "failed");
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
