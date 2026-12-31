// SPDX-License-Identifier: MIT
#include "IcloudStore.h"
#include "RememberStore.h"

#include <QCryptographicHash>
#include <QStringList>
#include <bb/pim/notebook/Notebook>
#include <bb/pim/notebook/NotebookEntryDescription>
#include <bb/pim/notebook/NotebookEntryFilter>

using namespace bb::pim::notebook;

static const char *kFolderPrefix = "iCloud: ";
static const char *kNoteMark = "\xE2\x80\x94 iCloud"; // first line of a note that is not in our folder
static const char *kCopySuffix = " (phone version)";

// Settings, where <key> is the CloudKit record name with '_' for '/':
// "icEntry/<key>" = entry id, "icHidden/<key>" = deleted on the phone,
// "icFolder/<key of the list>" = folder id, "icBase/<key>" = what SyncBerry wrote last
// ("list" = key of the reminder's list; missing in entries written before 0.8.3).

static QString keyOf(const QString &record)
{
    return QString(record).replace('/', '_');
}

static QStringList keysOf(const char *group)
{
    QSettings s;
    s.beginGroup(group);
    return s.childKeys();
}

static QString hashOf(const QString &title, const QString &text)
{
    const QString all = title.simplified() + QChar(0x1f) + text.simplified();
    return QString::fromLatin1(QCryptographicHash::hash(all.toUtf8(), QCryptographicHash::Sha1).toHex());
}

static QString hashOf(const NotebookEntry &entry)
{
    return hashOf(entry.title(), rememberPlainText(entry));
}

static bool isDone(const NotebookEntry &entry)
{
    return entry.status() == NotebookEntryStatus::Completed;
}

IcloudStore::IcloudStore(NotebookService *service)
    : m_service(service), m_inbox(service, "icloud", "iCloud Notes")
{
}

NotebookEntry IcloudStore::entryOf(const QString &key) const
{
    const QString id = m_settings.value("icEntry/" + key).toString();
    return id.isEmpty() ? NotebookEntry() : m_service->notebookEntry(NotebookEntryId(id));
}

// Remember can give the id of a deleted entry to another one.
bool IcloudStore::isOurs(const NotebookEntry &entry, const QVariantMap &base) const
{
    return entry.isValid()
        && (ttFormatDate(entry.creationDateTime()) == base.value("created").toString()
            || entry.title().simplified() == base.value("title").toString().simplified()
            || hashOf(entry) == base.value("hash").toString());
}

// from: the values that do not come from the entry ("record", "stamp", "source").
void IcloudStore::save(const QString &key, const NotebookEntry &entry, const QVariantMap &from)
{
    QVariantMap b = from;
    b.insert("title", entry.title());
    b.insert("hash", hashOf(entry));
    b.insert("created", ttFormatDate(entry.creationDateTime()));
    b.insert("due", ttFormatDate(entry.dueDateTime()));
    b.insert("completed", isDone(entry));
    m_settings.setValue("icBase/" + key, b);
    m_settings.setValue("icEntry/" + key, entry.id().toString());
}

void IcloudStore::forget(const QString &key)
{
    m_settings.remove("icEntry/" + key);
    m_settings.remove("icBase/" + key);
}

static QString withMark(const QString &text)
{
    return QString::fromUtf8(kNoteMark) + "\n\n" + text;
}

static QString withoutMark(const QString &text)
{
    const QString mark = QString::fromUtf8(kNoteMark);
    return text == mark || text.startsWith(mark + "\n") ? text.mid(mark.size()).trimmed() : text;
}

// Notes in a folder called iCloud Notes need no line that says so. They had one up to 0.14.0.
void IcloudStore::dropMark(const QString &key, NotebookEntry entry, QVariantMap base)
{
    const QString text = rememberPlainText(entry), bare = withoutMark(text);
    if (!m_inbox.ownFolder() || bare == text || base.value("record").toString().startsWith("Reminder/"))
        return;
    const bool edited = hashOf(entry) != base.value("hash").toString();
    NotebookEntryDescription d;
    d.setText(bare);
    entry.setDescription(d);
    if (m_service->updateNotebookEntry(entry, entry.parentNotebookId()) != NotebookServiceResult::Success || edited)
        return;
    const NotebookEntry written = m_service->notebookEntry(entry.id());
    base.insert("hash", hashOf(written.isValid() ? written : entry));
    m_settings.setValue("icBase/" + key, base);
}

void IcloudStore::checkPhone(QString *log)
{
    QMap<QString, QString> missing; // content hash -> key
    const QStringList keys = keysOf("icEntry");
    for (int i = 0; i < keys.size(); ++i) {
        const QVariantMap base = m_settings.value("icBase/" + keys.at(i)).toMap();
        const NotebookEntry e = entryOf(keys.at(i));
        if (isOurs(e, base)) {
            dropMark(keys.at(i), e, base);
            continue;
        }
        m_settings.remove("icEntry/" + keys.at(i));
        missing.insertMulti(base.value("hash").toString(), keys.at(i));
    }
    if (missing.isEmpty())
        return;

    // Moving an entry to another folder gives it a new id.
    const QSet<QString> linked = linkedEntries();
    const QList<Notebook> books = m_service->notebooks();
    for (int k = 0; k < books.size() && !missing.isEmpty(); ++k) {
        NotebookEntryFilter f;
        f.setParentNotebookId(books.at(k).id());
        const QList<NotebookEntry> entries = m_service->notebookEntries(f);
        for (int i = 0; i < entries.size() && !missing.isEmpty(); ++i) {
            if (linked.contains(entries.at(i).id().toString()))
                continue;
            const NotebookEntry e = m_service->notebookEntry(entries.at(i).id());
            if (!e.isValid() || !missing.contains(hashOf(e)))
                continue;
            const QString key = missing.take(hashOf(e));
            save(key, e, m_settings.value("icBase/" + key).toMap());
        }
    }
    for (QMap<QString, QString>::const_iterator it = missing.constBegin(); it != missing.constEnd(); ++it) {
        const QVariantMap base = m_settings.value("icBase/" + it.value()).toMap();
        *log += QString("Deleted on the phone, stays in iCloud: %1\n").arg(base.value("title").toString());
        forget(it.value());
        m_settings.setValue("icHidden/" + it.value(), base.value("record"));
    }
}

int IcloudStore::restoreDeleted()
{
    const QStringList hidden = keysOf("icHidden");
    for (int i = 0; i < hidden.size(); ++i)
        m_settings.remove("icHidden/" + hidden.at(i));
    return hidden.size();
}

// Whether the user wants the list of a reminder on the phone.
bool IcloudStore::wants(const QVariantMap &base, const SyncChoice &lists) const
{
    const QString list = base.value("list").toString();
    if (list.isEmpty() || lists.all())
        return true;
    foreach (const QString &id, lists.off)
        if (keyOf(id) == list)
            return false;
    foreach (const QString &id, lists.on)
        if (keyOf(id) == list)
            return true;
    return lists.automatic;
}

// Takes an entry off the phone that the user does not want there. iCloud keeps it.
void IcloudStore::leaveOut(const QString &key, int *count, QString *log)
{
    QVariantMap base = m_settings.value("icBase/" + key).toMap();
    const NotebookEntry e = entryOf(key);
    if (isOurs(e, base)) {
        if (hashOf(e) != base.value("hash").toString() || !e.attachments().isEmpty()) {
            if (!base.value("leftOut").toBool())
                *log += QString("No longer chosen, but changed on the phone, so it stays here: %1\n").arg(e.title());
            base.insert("leftOut", true);
            m_settings.setValue("icBase/" + key, base);
            return;
        }
        if (m_service->deleteNotebookEntry(e.id()) != NotebookServiceResult::Success && m_service->notebookEntry(e.id()).isValid())
            return; // next time
        ++*count;
    }
    forget(key);
}

static QString leftOutLine(int count)
{
    return QString("%1 iCloud entries taken off the phone, because their list or folder is not chosen. They stay in iCloud.\n").arg(count);
}

// Up to 0.11.0 the notes were in the built-in folder, in 0.12.0 in one for tasks.
void IcloudStore::bringNotes(QString *log)
{
    m_inbox.makeFolder(log);
    int count = 0;
    bool all = true;
    const QStringList keys = keysOf("icEntry");
    for (int i = 0; i < keys.size(); ++i) {
        const QString baseKey = "icBase/" + keys.at(i), entryKey = "icEntry/" + keys.at(i);
        const QVariantMap base = m_settings.value(baseKey).toMap();
        const NotebookEntry old = entryOf(keys.at(i));
        if (base.value("record").toString().startsWith("Reminder/") || !isOurs(old, base) || !old.attachments().isEmpty()
                || !m_inbox.mustMove(old))
            continue;
        const QString text = rememberPlainText(old), shown = m_inbox.ownFolder() ? withoutMark(text) : text;
        const NotebookEntry copy = m_inbox.bring(old, shown);
        if (!copy.isValid()) {
            *log += QString("Could not be moved to the notes: %1\n").arg(old.title());
            all = false;
            continue;
        }
        QVariantMap moved = base; // the rest stays, so edits are still seen
        moved.insert("created", ttFormatDate(copy.creationDateTime()));
        if (hashOf(old) == base.value("hash").toString())
            moved.insert("hash", hashOf(copy));
        m_settings.setValue(baseKey, moved);
        m_settings.setValue(entryKey, copy.id().toString());
        m_inbox.added();
        m_settings.sync(); // the link must be safe before the old one is gone
        if (m_service->deleteNotebookEntry(old.id()) != NotebookServiceResult::Success && m_service->notebookEntry(old.id()).isValid()) {
            m_settings.setValue(baseKey, base);
            m_settings.setValue(entryKey, old.id().toString());
            m_service->deleteNotebookEntry(copy.id());
            all = false;
            continue;
        }
        ++count;
    }
    if (count)
        *log += QString("%1 iCloud notes moved to their folder under Notes.\n").arg(count);
    if (all)
        m_inbox.brought();
    m_inbox.emptyOld(log);
}

void IcloudStore::fillJob(IcJob *job, QString *log)
{
    if (job->notes) {
        bringNotes(log);
        job->fresh = m_inbox.take(log);
    }
    job->lists = SyncChoice::load("icloud");
    job->folders = SyncChoice::load("icnotes");
    const QStringList keys = keysOf("icEntry");
    int left = 0;
    for (int i = 0; i < keys.size(); ++i) {
        const QVariantMap base = m_settings.value("icBase/" + keys.at(i)).toMap();
        if (!wants(base, job->lists)) {
            leaveOut(keys.at(i), &left, log);
            continue;
        }
        // Completed ones are only of interest again when they are open again.
        if (!base.value("source").toString().endsWith("|1"))
            job->known.insert(base.value("record").toString(), base.value("stamp").toString());
    }
    if (left)
        *log += leftOutLine(left);
    if (m_settings.contains("choiceDrop/icloud")) {
        const QStringList folders = keysOf("icFolder");
        for (int i = 0; i < folders.size(); ++i) {
            QVariantMap list;
            list.insert("list", folders.at(i));
            if (!wants(list, job->lists))
                removeEmptyFolder(m_service, "icFolder/" + folders.at(i));
        }
        m_settings.remove("choiceDrop/icloud");
    }
    const QStringList hidden = keysOf("icHidden");
    for (int i = 0; i < hidden.size(); ++i)
        job->skip.insert(m_settings.value("icHidden/" + hidden.at(i)).toString());
}

int IcloudStore::editedHere() const
{
    int edited = 0;
    const QStringList keys = keysOf("icEntry");
    for (int i = 0; i < keys.size(); ++i) {
        const QVariantMap base = m_settings.value("icBase/" + keys.at(i)).toMap();
        const NotebookEntry e = entryOf(keys.at(i));
        edited += isOurs(e, base) && (hashOf(e) != base.value("hash").toString() || isDone(e) != base.value("completed").toBool()
                                      || ttFormatDate(e.dueDateTime()) != base.value("due").toString());
    }
    return edited;
}

NotebookId IcloudStore::folderFor(const QString &list, const QString &name, QString *log)
{
    const QString key = "icFolder/" + keyOf(list);
    const QString wanted = kFolderPrefix + (name.isEmpty() ? QString("Reminders") : name);
    const QString stored = m_settings.value(key).toString();
    if (!stored.isEmpty()) {
        Notebook nb = m_service->notebook(NotebookId(stored));
        if (nb.isValid()) {
            if (!name.isEmpty() && nb.name() != wanted) {
                nb.setName(wanted);
                m_service->updateNotebook(nb);
            }
            return nb.id();
        }
    }
    Notebook nb;
    nb.setName(wanted);
    const NotebookServiceResult::Type r = m_service->addNotebook(&nb, m_service->defaultNotebook().id().accountKey());
    if (r != NotebookServiceResult::Success) {
        *log += QString("Could not create the folder: %1 (error %2)\n").arg(wanted).arg(int(r));
        return NotebookId();
    }
    m_settings.setValue(key, nb.id().toString());
    *log += "New folder: " + wanted + "\n";
    return nb.id();
}

// A reminder moved to another list in iCloud goes to that list's folder. Remember may refuse to
// move an entry or give it a new id, so a copy is written there first, then the old one is
// deleted. Edits made on the phone go along. An entry the user moved out of its folder stays put.
bool IcloudStore::followList(const IcItem &item, const NotebookId &folder, QString *log)
{
    const QString key = keyOf(item.record), list = keyOf(item.list);
    QVariantMap base = m_settings.value("icBase/" + key).toMap();
    if (base.value("list").toString() == list)
        return true;
    const NotebookEntry entry = entryOf(key);
    if (!isOurs(entry, base))
        return true;
    const QString here = entry.parentNotebookId().toString();
    bool moved = false;
    const QStringList lists = keysOf("icFolder");
    for (int i = 0; i < lists.size() && here != folder.toString(); ++i)
        moved = moved || m_settings.value("icFolder/" + lists.at(i)).toString() == here;
    if (moved && !entry.attachments().isEmpty()) {
        *log += QString("Moved to another list in iCloud, stays in its folder because it has attachments: %1\n").arg(entry.title());
        moved = false;
    }
    if (moved) {
        NotebookEntry copy;
        copy.setTitle(entry.title());
        copy.setDescription(entry.description());
        copy.setStatus(entry.status());
        if (entry.dueDateTime().isValid())
            copy.setDueDateTime(entry.dueDateTime());
        if (entry.reminderTime().isValid())
            copy.setReminderTime(entry.reminderTime());
        const NotebookServiceResult::Type r = m_service->addNotebookEntry(&copy, folder);
        if (r != NotebookServiceResult::Success) {
            *log += QString("Error (%1) moving to another folder: %2\n").arg(int(r)).arg(entry.title());
            return false;
        }
        const NotebookEntry written = m_service->notebookEntry(copy.id());
        base.insert("created", ttFormatDate((written.isValid() ? written : copy).creationDateTime()));
        m_settings.setValue("icEntry/" + key, copy.id().toString());
        const NotebookEntryId old = entry.id();
        if (m_service->deleteNotebookEntry(old) != NotebookServiceResult::Success && m_service->notebookEntry(old).isValid())
            *log += QString("Moved, but the old entry could not be deleted: %1\n").arg(entry.title());
        else
            *log += QString("Moved to another folder, as in iCloud: %1\n").arg(entry.title());
    }
    base.insert("list", list);
    m_settings.setValue("icBase/" + key, base);
    return true;
}

bool IcloudStore::write(const IcItem &item, const NotebookId &folder, QString *log)
{
    const QString key = keyOf(item.record);
    if (!item.isNote && !item.completed && !followList(item, folder, log))
        return false;
    QVariantMap base = m_settings.value("icBase/" + key).toMap();
    NotebookEntry entry = entryOf(key);
    const bool exists = isOurs(entry, base);
    if (!exists && item.completed) // completed before it ever got to the phone
        return true;
    // Remember's own repetition would make dates of its own next to Apple's, so it is only text.
    const QString text = item.isNote ? (m_inbox.ownFolder() ? item.text.trimmed() : withMark(item.text.trimmed()))
                       : item.repeats.isEmpty() ? item.text
                       : item.text.isEmpty() ? item.repeats : item.repeats + "\n\n" + item.text;
    const QString rest = "|" + ttFormatDate(item.due) + "|" + (item.completed ? "1" : "0");
    const QString source = hashOf(item.title, item.isNote ? item.text.trimmed() : text) + rest;
    const QString before = base.value("source").toString();
    // Up to 0.14.0 the source of a note had the mark in it.
    if (exists && (before == source || (item.isNote && before == hashOf(item.title, withMark(item.text.trimmed())) + rest))) {
        // Nothing new to show, edits made here stay.
        base.insert("source", source);
        base.insert("stamp", item.stamp);
        m_settings.setValue("icBase/" + key, base);
        return true;
    }

    NotebookServiceResult::Type r = NotebookServiceResult::Success;
    if (exists && hashOf(entry) != base.value("hash").toString() && hashOf(entry) != hashOf(item.title, text)) {
        NotebookEntry copy;
        copy.setTitle(entry.title() + kCopySuffix);
        NotebookEntryDescription d;
        d.setText(rememberPlainText(entry));
        copy.setDescription(d);
        copy.setStatus(NotebookEntryStatus::NotActionable);
        r = m_service->addNotebookEntry(&copy, m_service->defaultNotesNotebook().id());
        if (r != NotebookServiceResult::Success) {
            *log += QString("Changed on both sides and copying failed (error %1), so it was not overwritten: %2\n")
                        .arg(int(r)).arg(entry.title());
            return false;
        }
        *log += QString("Changed on both sides, the phone's version was kept as a note: %1\n").arg(entry.title());
        // Never copy the same edit twice, even if the write below fails.
        QVariantMap b = base;
        b.remove("source");
        b.remove("stamp");
        const bool wasDone = base.value("completed").toBool();
        save(key, entry, b);
        base = m_settings.value("icBase/" + key).toMap();
        base.insert("completed", wasDone);
    }
    // Ticked off here: stays so while Apple only changed something else.
    // The next date of a repeating one is open again.
    const bool nextDate = !item.repeats.isEmpty() && base.contains("source")
        && base.value("source").toString().section('|', 1, 1) != ttFormatDate(item.due);
    const bool completed = item.completed || (exists && !nextDate && isDone(entry) && !base.value("completed").toBool());
    if (!exists)
        entry = NotebookEntry();
    NotebookEntryDescription d;
    d.setText(text);
    entry.setTitle(item.title);
    entry.setDescription(d);
    entry.setStatus(item.isNote ? NotebookEntryStatus::NotActionable
                    : completed ? NotebookEntryStatus::Completed : NotebookEntryStatus::NotCompleted);
    if (item.due.isValid())
        entry.setDueDateTime(item.due);
    else
        entry.resetDueDateTime();
    if (item.isNote && !exists)
        m_inbox.adding(item.title, text);
    r = exists ? m_service->updateNotebookEntry(entry, entry.parentNotebookId()) : m_service->addNotebookEntry(&entry, folder);
    if (r != NotebookServiceResult::Success) {
        *log += QString("Error (%1) at: %2\n").arg(int(r)).arg(item.title);
        return false;
    }
    const NotebookEntry written = m_service->notebookEntry(entry.id());
    QVariantMap from;
    from.insert("record", item.record);
    from.insert("stamp", item.stamp);
    from.insert("source", source);
    if (!item.isNote)
        from.insert("list", keyOf(item.list));
    save(key, written.isValid() ? written : entry, from);
    if (item.isNote)
        m_inbox.added();
    if (completed != item.completed) { // still an edit made here
        QVariantMap b = m_settings.value("icBase/" + key).toMap();
        b.insert("completed", item.completed);
        m_settings.setValue("icBase/" + key, b);
    }
    return true;
}

bool IcloudStore::remove(const QString &key, QString *log)
{
    const QVariantMap base = m_settings.value("icBase/" + key).toMap();
    const NotebookEntry e = entryOf(key);
    if (isOurs(e, base)) {
        if (hashOf(e) != base.value("hash").toString() || !e.attachments().isEmpty()) {
            *log += QString("Deleted or locked in iCloud but changed on the phone, so it stays here: %1\n").arg(e.title());
            m_inbox.keep(e);
        } else {
            const NotebookServiceResult::Type r = m_service->deleteNotebookEntry(e.id());
            if (r != NotebookServiceResult::Success && m_service->notebookEntry(e.id()).isValid()) {
                *log += QString("Error (%1) at: %2\n").arg(int(r)).arg(e.title());
                return false;
            }
            *log += QString("Deleted or locked in iCloud, deleted from the phone too: %1\n").arg(base.value("title").toString());
        }
    }
    forget(key);
    return true;
}

void IcloudStore::noteCreated(const NewNoteResult &made, QString *log)
{
    const NotebookEntry note = m_inbox.settle(made, m_inbox.ownFolder() ? QString() : QString::fromUtf8(kNoteMark), log);
    if (!made.remote.isEmpty())
        *log += QString("New note in iCloud: %1\n").arg(made.note.title);
    SyncChoice choice = SyncChoice::load("icnotes");
    if (!made.remote.isEmpty() && !choice.all()) { // written here, so it is wanted here
        choice.on.insert(made.remote);
        choice.save("icnotes");
    }
    if (!note.isValid())
        return;
    const QString key = keyOf(made.remote), text = m_inbox.ownFolder() ? made.note.text : withMark(made.note.text);
    QVariantMap from;
    from.insert("record", made.remote);
    from.insert("stamp", made.stamp);
    from.insert("source", hashOf(made.note.title, made.note.text) + "||0");
    save(key, note, from);
    QVariantMap base = m_settings.value("icBase/" + key).toMap();
    base.insert("hash", hashOf(made.note.title, text));
    m_settings.setValue("icBase/" + key, base);
}

int IcloudStore::apply(const IcResult &result, QString *log)
{
    int failed = 0;
    for (int i = 0; i < result.created.size(); ++i)
        noteCreated(result.created.at(i), log);
    QMap<QString, NotebookId> folders;
    const SyncChoice lists = SyncChoice::load("icloud");
    int left = 0;
    for (int i = 0; i < result.items.size(); ++i) {
        const IcItem &item = result.items.at(i);
        if (item.record.isEmpty())
            continue;
        if (item.gone) {
            failed += !remove(keyOf(item.record), log);
            continue;
        }
        // The other way for a reminder is to be moved to a list the user does not want.
        if (item.leftOut || (!item.isNote && !lists.allows(item.list))) {
            leaveOut(keyOf(item.record), &left, log);
            continue;
        }
        NotebookId folder = m_inbox.folder();
        // A completed one is only looked up, so it needs no folder.
        if (!item.isNote && !item.completed) {
            if (!folders.contains(item.list))
                folders.insert(item.list, folderFor(item.list, result.lists.value(item.list), log));
            folder = folders.value(item.list);
            if (!folder.isValid()) {
                ++failed;
                continue;
            }
        }
        failed += !write(item, folder, log);
    }
    if (left)
        *log += leftOutLine(left);
    return failed;
}
