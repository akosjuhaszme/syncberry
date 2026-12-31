// SPDX-License-Identifier: MIT
#include "NoteInbox.h"
#include "RememberStore.h"
#include "SyncChoice.h"
#include "Version.h"

#include <QCryptographicHash>
#include <QStringList>
#include <QUuid>
#include <QVariantMap>
#include <bb/pim/notebook/Notebook>
#include <bb/pim/notebook/NotebookDomain>
#include <bb/pim/notebook/NotebookEntryDescription>
#include <bb/pim/notebook/NotebookEntryFilter>

using namespace bb::pim::notebook;

static const int kMaxAtOnce = 10;
static const int kMaxTitle = 100; // characters, if the first line has to be the title

// State of an entry: "created" (Remember reuses ids), "uuid", "tried", "sent" = id at the
// service, "hash" = what was sent, "refused" = version and hash the service did not take.

QSet<QString> linkedEntries()
{
    QSettings s;
    QSet<QString> ids;
    static const char *const groups[] = { "entry", "notionEntry", "icEntry" };
    for (int g = 0; g < 3; ++g) {
        s.beginGroup(groups[g]);
        const QStringList keys = s.childKeys();
        for (int i = 0; i < keys.size(); ++i)
            ids.insert(s.value(keys.at(i)).toString().section('|', 0, 0));
        s.endGroup();
    }
    return ids;
}

// Takes "#tag" out where it is a word of its own, with its line if there is nothing else on it.
static bool cutTag(QString *text, const QString &tag)
{
    const QString word = "#" + tag;
    QStringList lines = text->split('\n');
    bool found = false;
    for (int i = lines.size() - 1; i >= 0; --i) {
        QString line = lines.at(i);
        bool here = false;
        for (int at = line.indexOf(word, 0, Qt::CaseInsensitive); at >= 0; at = line.indexOf(word, at, Qt::CaseInsensitive)) {
            const int end = at + word.size();
            const QChar next = end < line.size() ? line.at(end) : QChar(' ');
            if ((at > 0 && !line.at(at - 1).isSpace()) || next.isLetterOrNumber() || next == '_' || next == '-') {
                at = end;
                continue;
            }
            here = true;
            line.remove(at, word.size());
            if (at > 0 && (at == line.size() || line.at(at).isSpace()))
                line.remove(--at, 1); // one of the two spaces around it
            else if (at < line.size() && line.at(at).isSpace())
                line.remove(at, 1);
        }
        if (!here)
            continue;
        found = true;
        if (line.trimmed().isEmpty())
            lines.removeAt(i);
        else
            lines[i] = line;
    }
    if (found)
        *text = lines.join("\n");
    return found;
}

// A note that came from one of the services, or was one of theirs.
static bool isMarked(const QString &text)
{
    return text.startsWith(QString::fromUtf8("\xE2\x80\x94 Notion")) || text.startsWith(QString::fromUtf8("\xE2\x80\x94 iCloud"));
}

// The note without the tag that sends it.
NewNote NoteInbox::read(const NotebookEntry &entry, bool *tagged) const
{
    NewNote n;
    n.entry = entry.id().toString();
    n.title = entry.title();
    n.text = rememberPlainText(entry);
    const bool inTitle = cutTag(&n.title, m_kind), inText = cutTag(&n.text, m_kind);
    if (tagged)
        *tagged = inTitle || inText;
    n.title = n.title.simplified();
    n.text = n.text.trimmed();
    if (n.title.isEmpty()) {
        const QString first = n.text.section('\n', 0, 0).simplified();
        n.title = first.left(kMaxTitle);
        if (n.title == first)
            n.text = n.text.section('\n', 1).trimmed();
    }
    return n;
}

static QString hashOf(const NewNote &n)
{
    const QString all = n.title + QChar(0x1f) + n.text;
    return QString::fromLatin1(QCryptographicHash::hash(all.toUtf8(), QCryptographicHash::Sha1).toHex());
}

QString NoteInbox::stateKey(const QString &entry) const
{
    return m_kind + "New/" + QString(entry).replace('/', '_');
}

void NoteInbox::makeFolder(QString *log)
{
    removeHalfAdded();
    const QString key = "inbox/" + m_kind, oldKey = "inboxOld/" + m_kind, refused = "inboxNone/" + m_kind;
    const QString name = QString::fromUtf8(m_name);
    Notebook now = m_service->notebook(NotebookId(m_settings.value(key).toString()));
    if (now.isValid() && now.domain() == NotebookDomain::Notes)
        return;
    if (now.isValid()) { // Remember wants names to differ
        m_settings.setValue(oldKey, now.id().toString());
        now.setName(name + " (old)");
        m_service->updateNotebook(now);
    }
    m_settings.remove(key);
    if (m_settings.value(refused).toString() == SYNCBERRY_VERSION)
        return;
    // Remember may refuse a name, even one of a folder that was deleted.
    const QString names[] = { name, name.contains("Notes") ? name + " 2" : name + " Notes", "SyncBerry " + name };
    QString why;
    for (int i = 0; i < 3; ++i) {
        Notebook nb(NotebookDomain::Notes);
        nb.setName(names[i]);
        const NotebookServiceResult::Type r = m_service->addNotebook(&nb, m_service->defaultNotesNotebook().id().accountKey());
        now = r == NotebookServiceResult::Success ? m_service->notebook(nb.id()) : Notebook();
        if (now.isValid() && now.domain() == NotebookDomain::Notes) {
            m_settings.setValue(key, now.id().toString());
            m_settings.sync();
            *log += "New folder for notes: " + names[i] + (why.isEmpty() ? QString() : " (" + why + ")") + "\n";
            return;
        }
        why += QString(why.isEmpty() ? "" : ", ") + names[i] + ": "
            + (r != NotebookServiceResult::Success ? QString("error %1").arg(int(r)) : now.isValid() ? QString("became a task folder") : QString("not found"));
        if (now.isValid()) {
            m_service->deleteNotebook(now.id());
            m_settings.setValue(refused, SYNCBERRY_VERSION); // it will not change its mind
            break;
        }
    }
    const QString told = "inboxTold/" + m_kind;
    if (m_settings.value(told).toString() != SYNCBERRY_VERSION)
        *log += QString("Remember made no folder for notes (%1). The notes are in its general notes folder; "
                        "to send a new one, write #%2 in it.\n").arg(why, m_kind);
    m_settings.setValue(told, SYNCBERRY_VERSION);
    m_settings.sync();
}

QString NoteInbox::folderName() const
{
    return ownFolder() ? m_service->notebook(folder()).name() : QString();
}

static QString wholeHash(const QString &title, const QString &text)
{
    const QString all = title.simplified() + QChar(0x1f) + text.simplified();
    return QString::fromLatin1(QCryptographicHash::hash(all.toUtf8(), QCryptographicHash::Sha1).toHex());
}

void NoteInbox::adding(const QString &title, const QString &text)
{
    m_settings.setValue("inboxAdding/" + m_kind, wholeHash(title, text));
    m_settings.sync();
}

void NoteInbox::added()
{
    m_settings.remove("inboxAdding/" + m_kind); // saved together with the link
}

void NoteInbox::removeHalfAdded()
{
    const QString key = "inboxAdding/" + m_kind, hash = m_settings.value(key).toString();
    if (hash.isEmpty())
        return;
    const QSet<QString> linked = linkedEntries();
    NotebookEntryFilter f;
    f.setParentNotebookId(folder());
    const QList<NotebookEntry> entries = m_service->notebookEntries(f);
    for (int i = 0; i < entries.size(); ++i) {
        if (linked.contains(entries.at(i).id().toString()))
            continue;
        const NotebookEntry e = m_service->notebookEntry(entries.at(i).id());
        if (!e.isValid() || !e.attachments().isEmpty() || wholeHash(e.title(), rememberPlainText(e)) != hash)
            continue;
        remove(e); // it comes again from where it was copied
        break;
    }
    m_settings.remove(key);
    m_settings.sync();
}

void NoteInbox::keep(const NotebookEntry &note)
{
    QVariantMap state;
    state.insert("created", ttFormatDate(note.creationDateTime()));
    state.insert("kept", true);
    m_settings.setValue(stateKey(note.id().toString()), state);
}

bool NoteInbox::ownFolder() const
{
    const QString id = m_settings.value("inbox/" + m_kind).toString();
    return !id.isEmpty() && m_service->notebook(NotebookId(id)).isValid();
}

NotebookId NoteInbox::folder() const
{
    return ownFolder() ? NotebookId(m_settings.value("inbox/" + m_kind).toString()) : m_service->defaultNotesNotebook().id();
}

bool NoteInbox::mustMove(const NotebookEntry &note) const
{
    const QString old = m_settings.value("inboxOld/" + m_kind).toString(), here = note.parentNotebookId().toString();
    return (!old.isEmpty() && here == old)
        || (!m_settings.contains("inboxBrought/" + m_kind) && ownFolder() && here == m_service->defaultNotesNotebook().id().toString());
}

void NoteInbox::brought()
{
    if (ownFolder())
        m_settings.setValue("inboxBrought/" + m_kind, true);
    else // they are in the built-in folder until there is one
        m_settings.remove("inboxBrought/" + m_kind);
}

NotebookEntry NoteInbox::copyTo(const NotebookEntry &note, const QString &text, const NotebookId &folder)
{
    NotebookEntry copy;
    NotebookEntryDescription d;
    d.setText(text);
    copy.setTitle(note.title());
    copy.setDescription(d);
    copy.setStatus(NotebookEntryStatus::NotActionable);
    adding(note.title(), text);
    if (m_service->addNotebookEntry(&copy, folder) != NotebookServiceResult::Success)
        return NotebookEntry();
    const NotebookEntry written = m_service->notebookEntry(copy.id());
    return written.isValid() ? written : copy;
}

NotebookEntry NoteInbox::bring(const NotebookEntry &note, const QString &text)
{
    return copyTo(note, text, folder());
}

void NoteInbox::emptyOld(QString *log)
{
    const QString key = "inboxOld/" + m_kind;
    const NotebookId old(m_settings.value(key).toString());
    if (old.toString().isEmpty())
        return;
    if (!m_service->notebook(old).isValid()) { // deleted by the user
        m_settings.remove(key);
        return;
    }
    const QSet<QString> linked = linkedEntries();
    NotebookEntryFilter f;
    f.setParentNotebookId(old);
    const QList<NotebookEntry> entries = m_service->notebookEntries(f);
    int files = 0;
    for (int i = 0; i < entries.size(); ++i) {
        const NotebookEntry e = m_service->notebookEntry(entries.at(i).id());
        if (!e.isValid())
            continue;
        if (!e.attachments().isEmpty()) { // only the user can move these
            ++files;
            continue;
        }
        if (linked.contains(e.id().toString()))
            continue; // the next sync tries again, or it is of another service
        // Written there to be sent, so it still is. What is known about it goes along, or a note
        // whose answer got lost could be sent twice. Ticked off ones were not sent.
        const QString text = rememberPlainText(e);
        const bool send = e.status() != NotebookEntryStatus::Completed && !isMarked(text);
        const QString oldKey = stateKey(e.id().toString());
        QVariantMap state = m_settings.value(oldKey).toMap();
        const bool known = state.value("created").toString() == ttFormatDate(e.creationDateTime());
        const NotebookEntry copy = copyTo(e, send && !ownFolder() ? text + "\n\n#" + m_kind : text,
                                          send ? folder() : m_service->defaultNotesNotebook().id());
        if (!copy.isValid()) {
            *log += QString("Could not be moved to the notes: %1\n").arg(e.title());
            continue;
        }
        const QString newKey = stateKey(copy.id().toString());
        m_settings.remove(newKey);
        if (known) {
            state.insert("created", ttFormatDate(copy.creationDateTime()));
            m_settings.setValue(newKey, state);
        }
        m_settings.sync();
        const bool gone = remove(e);
        added();
        if (!gone) { // never two of them
            m_service->deleteNotebookEntry(copy.id());
            m_settings.remove(newKey);
        }
    }
    const QString name = m_service->notebook(old).name(), told = "inboxFiles/" + m_kind;
    removeEmptyFolder(m_service, key);
    if (!m_settings.contains(key)) {
        m_settings.remove(told);
        *log += QString("The empty task folder \"%1\" was removed.\n").arg(name);
    } else if (files > 0 && m_settings.value(told).toInt() != files) {
        m_settings.setValue(told, files);
        *log += QString("%1 entries with attachments stay in the task folder \"%2\", because only you can move them.\n").arg(files).arg(name);
    }
    m_settings.sync();
}

bool NoteInbox::remove(const NotebookEntry &entry)
{
    if (m_service->deleteNotebookEntry(entry.id()) != NotebookServiceResult::Success && m_service->notebookEntry(entry.id()).isValid())
        return false;
    m_settings.remove(stateKey(entry.id().toString()));
    return true;
}

QList<NewNote> NoteInbox::take(QString *log)
{
    QList<NewNote> out;
    const QSet<QString> linked = linkedEntries();
    NotebookEntryFilter f;
    f.setParentNotebookId(folder());
    QList<NotebookEntry> entries = m_service->notebookEntries(f);
    const int own = ownFolder() ? entries.size() : 0; // these need no tag
    if (ownFolder()) {
        f.setParentNotebookId(m_service->defaultNotesNotebook().id());
        entries += m_service->notebookEntries(f);
    }
    QSet<QString> here;
    for (int i = 0; i < entries.size(); ++i) {
        const QString id = entries.at(i).id().toString();
        here.insert(stateKey(id).section('/', 1));
        if (linked.contains(id))
            continue;
        const NotebookEntry e = m_service->notebookEntry(entries.at(i).id());
        if (!e.isValid())
            continue;
        bool tagged = false;
        NewNote n = read(e, &tagged);
        if ((i >= own && !tagged) || n.title.isEmpty() || isMarked(n.text))
            continue;
        const QString created = ttFormatDate(e.creationDateTime()), hash = hashOf(n);
        QVariantMap state = m_settings.value(stateKey(id)).toMap();
        if (state.value("created").toString() != created
                || (state.contains("sent") && state.value("hash").toString() != hash))
            state.clear();
        if (state.contains("kept"))
            continue;
        if (state.contains("sent")) { // only its deletion was left
            remove(e);
            continue;
        }
        const QString refused = QString(SYNCBERRY_VERSION " ") + hash;
        if (state.value("refused").toString() == refused)
            continue;
        state.insert("created", created);
        if (!e.attachments().isEmpty()) {
            *log += QString("Not sent, because it has an attachment: %1\n").arg(n.title);
            state.insert("refused", refused);
            m_settings.setValue(stateKey(id), state);
            continue;
        }
        if (out.size() == kMaxAtOnce)
            continue; // the next sync goes on
        if (state.value("uuid").toString().isEmpty())
            state.insert("uuid", QUuid::createUuid().toString().mid(1, 36).toUpper());
        n.uuid = state.value("uuid").toString();
        n.tried = state.value("tried").toDateTime();
        if (!n.tried.isValid()) // in case this program ends before the answer
            state.insert("tried", QDateTime::currentDateTime());
        m_settings.setValue(stateKey(id), state);
        out << n;
    }
    m_settings.sync();
    if (m_settings.contains("inboxOld/" + m_kind)) // something may still wait in the old folder
        return out;
    m_settings.beginGroup(m_kind + "New");
    const QStringList known = m_settings.childKeys();
    for (int i = 0; i < known.size(); ++i)
        if (!here.contains(known.at(i)))
            m_settings.remove(known.at(i));
    m_settings.endGroup();
    m_settings.sync();
    return out;
}

NotebookEntry NoteInbox::settle(const NewNoteResult &result, const QString &mark, QString *log)
{
    const QString key = stateKey(result.note.entry);
    QVariantMap state = m_settings.value(key).toMap();
    if (result.remote.isEmpty()) {
        if (!result.unclear)
            state.remove("tried");
        if (!result.keepTrying)
            state.insert("refused", QString(SYNCBERRY_VERSION " ") + hashOf(result.note));
        m_settings.setValue(key, state);
        *log += QString("New note not sent (%1): %2\n").arg(result.problem, result.note.title);
        return NotebookEntry();
    }
    // First of all, so that it is never sent twice whatever happens below.
    state.insert("sent", result.remote);
    state.insert("hash", hashOf(result.note));
    m_settings.setValue(key, state);
    m_settings.sync();

    const NotebookEntry e = m_service->notebookEntry(NotebookEntryId(result.note.entry));
    const bool same = e.isValid() && ttFormatDate(e.creationDateTime()) == state.value("created").toString();
    if (!same) { // deleted meanwhile
        m_settings.remove(key);
        return NotebookEntry();
    }
    const NewNote now = read(e); // it may have been edited meanwhile
    NotebookEntry note = e;
    NotebookEntryDescription d;
    d.setText(mark.isEmpty() ? now.text : mark + "\n\n" + now.text);
    note.setTitle(now.title.isEmpty() ? result.note.title : now.title);
    note.setDescription(d);
    const NotebookServiceResult::Type r = m_service->updateNotebookEntry(note, e.parentNotebookId());
    if (r != NotebookServiceResult::Success) {
        *log += QString("Error (%1) at: %2\n").arg(int(r)).arg(result.note.title);
        return NotebookEntry();
    }
    m_settings.remove(key);
    const NotebookEntry written = m_service->notebookEntry(note.id());
    return written.isValid() ? written : note;
}
