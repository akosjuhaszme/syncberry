// SPDX-License-Identifier: MIT
#include "NotionStore.h"
#include "RememberStore.h"
#include "Version.h"

#include <QDateTime>
#include <QStringList>
#include <bb/pim/notebook/Notebook>
#include <bb/pim/notebook/NotebookEntryDescription>
#include <bb/pim/notebook/NotebookEntryFilter>

using namespace bb::pim::notebook;

static const char *kCopySuffix = " (phone version)";

// Settings: "notionEntry/<page id>" = entry id, "notionBase/<page id>" = what
// SyncBerry wrote last, "notionHidden/<page id>" = deleted on the phone.

NotionStore::NotionStore(NotebookService *service)
    : m_service(service), m_inbox(service, "notion", "Notion")
{
}

static QString contentHash(const NotebookEntry &entry)
{
    return notionHash(entry.title(), rememberPlainText(entry));
}

static QString oldHash(const NotebookEntry &entry)
{
    return notionOldHash(entry.title(), rememberPlainText(entry));
}

static QStringList keysOf(const char *group)
{
    QSettings s;
    s.beginGroup(group);
    return s.childKeys();
}

// Remember can give the id of a deleted entry to another one.
bool NotionStore::isOurs(const NotebookEntry &entry, const QVariantMap &base) const
{
    return entry.isValid()
        && (ttFormatDate(entry.creationDateTime()) == base.value("created").toString()
            || entry.title().simplified() == base.value("title").toString().simplified()
            || contentHash(entry) == base.value("hash").toString()
            || oldHash(entry) == base.value("hash").toString());
}

void NotionStore::save(const QString &pageId, const NotebookEntry &entry, const QString &edited)
{
    QVariantMap b;
    b.insert("title", entry.title());
    b.insert("hash", contentHash(entry));
    b.insert("created", ttFormatDate(entry.creationDateTime()));
    b.insert("edited", edited);
    m_settings.setValue("notionBase/" + pageId, b);
    m_settings.setValue("notionEntry/" + pageId, entry.id().toString());
}

void NotionStore::forget(const QString &pageId)
{
    m_settings.remove("notionEntry/" + pageId);
    m_settings.remove("notionBase/" + pageId);
}

// Notes in a folder called Notion need no line that names it. They had one up to 0.14.0, up to
// 0.7.0 as the last one. The hash leaves that line out, so an edit made here is still seen.
void NotionStore::dropMark(const QString &pageId, NotebookEntry entry, const QVariantMap &base)
{
    const QString text = rememberPlainText(entry), bare = notionPageText(text);
    if (!m_inbox.ownFolder() || bare == text)
        return;
    const bool old = oldHash(entry) == base.value("hash").toString();
    NotebookEntryDescription d;
    d.setText(bare.trimmed());
    entry.setDescription(d);
    if (m_service->updateNotebookEntry(entry, entry.parentNotebookId()) != NotebookServiceResult::Success || !old)
        return;
    const NotebookEntry written = m_service->notebookEntry(entry.id());
    save(pageId, written.isValid() ? written : entry, base.value("edited").toString());
}

QString NotionStore::noteText(const QString &pageText) const
{
    return m_inbox.ownFolder() ? pageText.trimmed() : notionNoteText(pageText);
}

bool NotionStore::hasTitle(const QString &title) const
{
    const QStringList pages = keysOf("notionEntry");
    for (int i = 0; i < pages.size(); ++i)
        if (m_settings.value("notionBase/" + pages.at(i)).toMap().value("title").toString().simplified() == title.simplified())
            return true;
    return false;
}

void NotionStore::checkPhone(QString *log)
{
    QMap<QString, QString> missing; // content hash -> page id
    const QStringList pages = keysOf("notionEntry");
    for (int i = 0; i < pages.size(); ++i) {
        const QVariantMap base = m_settings.value("notionBase/" + pages.at(i)).toMap();
        const NotebookEntry e = m_service->notebookEntry(
            NotebookEntryId(m_settings.value("notionEntry/" + pages.at(i)).toString()));
        if (isOurs(e, base)) {
            dropMark(pages.at(i), e, base);
            continue;
        }
        m_settings.remove("notionEntry/" + pages.at(i));
        missing.insertMulti(base.value("hash").toString(), pages.at(i));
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
            QString hash = e.isValid() ? contentHash(e) : QString();
            if (e.isValid() && !missing.contains(hash))
                hash = oldHash(e);
            if (!missing.contains(hash))
                continue;
            const QString page = missing.take(hash);
            save(page, e, m_settings.value("notionBase/" + page).toMap().value("edited").toString());
        }
    }
    for (QMap<QString, QString>::const_iterator it = missing.constBegin(); it != missing.constEnd(); ++it) {
        *log += QString("Deleted on the phone, stays in Notion: %1\n")
                    .arg(m_settings.value("notionBase/" + it.value()).toMap().value("title").toString());
        forget(it.value());
        m_settings.setValue("notionHidden/" + it.value(), true);
    }
}

int NotionStore::restoreDeleted()
{
    const QStringList hidden = keysOf("notionHidden");
    for (int i = 0; i < hidden.size(); ++i)
        m_settings.remove("notionHidden/" + hidden.at(i));
    return hidden.size();
}

// Up to 0.11.0 the notes were in the built-in folder, in 0.12.0 in one for tasks.
void NotionStore::bringNotes(QString *log)
{
    m_inbox.makeFolder(log);
    int count = 0;
    bool all = true;
    const QStringList pages = keysOf("notionEntry");
    for (int i = 0; i < pages.size(); ++i) {
        const QString baseKey = "notionBase/" + pages.at(i), entryKey = "notionEntry/" + pages.at(i);
        const QVariantMap base = m_settings.value(baseKey).toMap();
        const NotebookEntry old = m_service->notebookEntry(NotebookEntryId(m_settings.value(entryKey).toString()));
        if (!isOurs(old, base) || !old.attachments().isEmpty() || !m_inbox.mustMove(old))
            continue;
        const NotebookEntry copy = m_inbox.bring(old, m_inbox.ownFolder() ? notionPageText(rememberPlainText(old)).trimmed() : rememberPlainText(old));
        if (!copy.isValid()) {
            *log += QString("Could not be moved to the notes: %1\n").arg(old.title());
            all = false;
            continue;
        }
        QVariantMap moved = base; // the rest stays, so edits are still seen
        moved.insert("created", ttFormatDate(copy.creationDateTime()));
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
        *log += QString("%1 Notion notes moved to their folder under Notes.\n").arg(count);
    if (all)
        m_inbox.brought();
    m_inbox.emptyOld(log);
}

void NotionStore::fillJob(NotionJob *job, QString *log)
{
    bringNotes(log);
    job->fresh = m_inbox.take(log);
    job->parent = m_settings.value("notionParent").toString().section('|', 0, 0);
    if (!job->parent.isEmpty() && job->parent != "top" && job->parent.mid(1, 1) != ":")
        job->parent.prepend("p:"); // only pages could be chosen up to 0.16
    job->choice = SyncChoice::load("notion");
    const QVariantMap nodes = m_settings.value("notionNodes").toMap();
    for (QVariantMap::const_iterator it = nodes.constBegin(); it != nodes.constEnd(); ++it)
        job->nodes.insert(it.key(), it.value().toString());
    const QStringList pages = keysOf("notionEntry");
    for (int i = 0; i < pages.size(); ++i) {
        const QVariantMap base = m_settings.value("notionBase/" + pages.at(i)).toMap();
        job->known.insert(pages.at(i), base.value("edited").toString());
        if (base.value("unshared").toBool())
            job->unshared.insert(pages.at(i));
    }
    const QStringList hidden = keysOf("notionHidden");
    for (int i = 0; i < hidden.size(); ++i)
        job->skip.insert(hidden.at(i));
}

// Marks an edit Notion cannot take, so that it is tried again only when it
// changes or after an update of SyncBerry.
static QString refusal(const QString &hash)
{
    return QString(SYNCBERRY_VERSION " ") + hash;
}

QList<NotionEdit> NotionStore::phoneEdits() const
{
    QList<NotionEdit> out;
    const QStringList pages = keysOf("notionEntry");
    for (int i = 0; i < pages.size(); ++i) {
        const QVariantMap base = m_settings.value("notionBase/" + pages.at(i)).toMap();
        const NotebookEntry e = m_service->notebookEntry(
            NotebookEntryId(m_settings.value("notionEntry/" + pages.at(i)).toString()));
        if (!isOurs(e, base) || base.value("unshared").toBool())
            continue;
        NotionEdit edit;
        edit.hash = contentHash(e);
        edit.baseHash = base.value("hash").toString();
        if (edit.hash == edit.baseHash || base.value("refused").toString() == refusal(edit.hash))
            continue;
        edit.id = pages.at(i);
        edit.title = e.title();
        edit.text = notionPageText(rememberPlainText(e));
        edit.baseEdited = base.value("edited").toString();
        out << edit;
    }
    return out;
}

void NotionStore::noteCreated(const NewNoteResult &made, QString *log)
{
    const NotebookEntry note = m_inbox.settle(made, noteText(QString()).trimmed(), log);
    if (!made.remote.isEmpty())
        *log += QString("New page in Notion: %1\n").arg(made.note.title);
    SyncChoice choice = SyncChoice::load("notion");
    if (!made.remote.isEmpty() && !choice.all()) { // written here, so it is wanted here
        choice.on.insert(made.remote);
        choice.save("notion");
    }
    if (!note.isValid())
        return;
    save(made.remote, note, QString()); // read the page next time
    const QString key = "notionBase/" + made.remote;
    QVariantMap base = m_settings.value(key).toMap();
    base.insert("hash", notionHash(made.note.title, notionNoteText(made.note.text)));
    m_settings.setValue(key, base);
}

void NotionStore::noteSent(const NotionSent &sent, QString *log)
{
    const QString key = "notionBase/" + sent.id;
    QVariantMap base = m_settings.value(key).toMap();
    if (sent.problem.isEmpty()) {
        base.insert("title", sent.title);
        base.insert("hash", sent.hash);
        base.insert("edited", QString()); // read the page again next time
        base.remove("refused");
        if (sent.wrote)
            *log += QString("Changed in Notion too: %1\n").arg(sent.title);
    } else {
        if (!sent.keepTrying)
            base.insert("refused", refusal(sent.hash));
        *log += QString("Stays on the phone only (%1): %2\n").arg(sent.problem, sent.title);
    }
    m_settings.setValue(key, base);
}

bool NotionStore::write(const NotionPage &page, QString *log)
{
    const QVariantMap base = m_settings.value("notionBase/" + page.id).toMap();
    NotebookEntry entry = m_service->notebookEntry(
        NotebookEntryId(m_settings.value("notionEntry/" + page.id).toString()));
    const bool exists = isOurs(entry, base);
    const QString text = noteText(page.text);

    // Notion only tells the minute of an edit, so one that is just a moment old
    // may be followed by another with the same time: read the page again next time.
    const int age = ttParseDate(page.edited).secsTo(QDateTime::currentDateTime());
    const QString edited = age > -120 && age < 120 ? QString() : page.edited;

    NotebookServiceResult::Type r = NotebookServiceResult::Success;
    if (exists) {
        const QString now = contentHash(entry);
        const QString wanted = notionHash(page.title, text);
        if (now == wanted) {
            save(page.id, entry, edited);
            return true;
        }
        if (wanted == base.value("hash").toString()
                || notionOldHash(page.title, notionOldNoteText(page.text)) == base.value("hash").toString()) { // only edited on the phone
            QVariantMap b = base;
            b.insert("edited", edited);
            m_settings.setValue("notionBase/" + page.id, b);
            return true;
        }
        const NotebookId folder = entry.parentNotebookId();
        if (now != base.value("hash").toString()) {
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
            *log += QString("Changed on both sides, the phone's version was kept as a copy: %1\n").arg(entry.title());
            // Never copy the same edit twice, even if the write below fails.
            save(page.id, entry, QString());
        }
        NotebookEntryDescription d;
        d.setText(text);
        entry.setTitle(page.title);
        entry.setDescription(d);
        r = m_service->updateNotebookEntry(entry, folder);
    } else {
        NotebookEntryDescription d;
        d.setText(text);
        entry = NotebookEntry();
        entry.setTitle(page.title);
        entry.setDescription(d);
        entry.setStatus(NotebookEntryStatus::NotActionable);
        m_inbox.adding(page.title, text);
        r = m_service->addNotebookEntry(&entry, m_inbox.folder());
    }
    if (r != NotebookServiceResult::Success) {
        *log += QString("Error (%1) at: %2\n").arg(int(r)).arg(page.title);
        return false;
    }
    const NotebookEntry written = m_service->notebookEntry(entry.id());
    save(page.id, written.isValid() ? written : entry, edited);
    m_inbox.added();
    return true;
}

bool NotionStore::remove(const QString &pageId, QString *log)
{
    const QVariantMap base = m_settings.value("notionBase/" + pageId).toMap();
    const NotebookEntry e = m_service->notebookEntry(
        NotebookEntryId(m_settings.value("notionEntry/" + pageId).toString()));
    if (isOurs(e, base)) {
        if (contentHash(e) != base.value("hash").toString() || !e.attachments().isEmpty()) {
            *log += QString("Deleted in Notion but changed on the phone, so it stays here: %1\n").arg(e.title());
            m_inbox.keep(e);
        } else {
            const NotebookServiceResult::Type r = m_service->deleteNotebookEntry(e.id());
            if (r != NotebookServiceResult::Success && m_service->notebookEntry(e.id()).isValid()) {
                *log += QString("Error (%1) at: %2\n").arg(int(r)).arg(e.title());
                return false;
            }
            *log += QString("Deleted in Notion, deleted from the phone too: %1\n").arg(base.value("title").toString());
        }
    }
    forget(pageId);
    return true;
}

// Takes a page off the phone that the user does not want there. Notion keeps it.
void NotionStore::leaveOut(const QString &pageId, int *count, QString *log)
{
    const QString key = "notionBase/" + pageId;
    QVariantMap base = m_settings.value(key).toMap();
    const NotebookEntry e = m_service->notebookEntry(
        NotebookEntryId(m_settings.value("notionEntry/" + pageId).toString()));
    if (isOurs(e, base)) {
        if (contentHash(e) != base.value("hash").toString() || !e.attachments().isEmpty()) {
            if (!base.value("leftOut").toBool())
                *log += QString("No longer chosen, but changed on the phone, so it stays here: %1\n").arg(e.title());
            base.insert("leftOut", true);
            m_settings.setValue(key, base);
            return;
        }
        if (m_service->deleteNotebookEntry(e.id()) != NotebookServiceResult::Success && m_service->notebookEntry(e.id()).isValid())
            return; // next time
        ++*count;
    }
    forget(pageId);
}

int NotionStore::apply(const NotionResult &result, QString *log)
{
    int failed = 0;
    for (int i = 0; i < result.sent.size(); ++i)
        noteSent(result.sent.at(i), log);
    for (int i = 0; i < result.created.size(); ++i)
        noteCreated(result.created.at(i), log);
    for (int i = 0; i < result.changed.size(); ++i)
        failed += !write(result.changed.at(i), log);
    for (int i = 0; i < result.trashed.size(); ++i)
        failed += !remove(result.trashed.at(i), log);
    int left = 0;
    for (int i = 0; i < result.leftOut.size(); ++i)
        leaveOut(result.leftOut.at(i), &left, log);
    if (left)
        *log += QString("%1 Notion notes taken off the phone, because their pages are not chosen. They stay in Notion.\n").arg(left);
    if (!result.nodes.isEmpty()) {
        QVariantMap nodes;
        for (QMap<QString, QString>::const_iterator it = result.nodes.constBegin(); it != result.nodes.constEnd(); ++it)
            nodes.insert(it.key(), it.value());
        m_settings.setValue("notionNodes", nodes);
    }
    const QStringList pages = keysOf("notionEntry");
    for (int i = 0; i < pages.size(); ++i) {
        const QString key = "notionBase/" + pages.at(i);
        QVariantMap base = m_settings.value(key).toMap();
        const bool before = base.value("unshared").toBool();
        const bool now = result.unshared.contains(pages.at(i)) || (before && !result.seen.contains(pages.at(i)));
        if (now == before)
            continue;
        base.insert("unshared", now);
        m_settings.setValue(key, base);
        if (now)
            *log += QString("No longer shared by Notion, stays on the phone: %1\n").arg(base.value("title").toString());
    }
    return failed;
}
