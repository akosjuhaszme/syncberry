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

bool NoteInbox::inOldFolder(const NotebookEntry &note) const
{
    const QString folder = m_settings.value("inbox/" + m_kind).toString();
    return !folder.isEmpty() && note.parentNotebookId().toString() == folder;
}

NotebookEntry NoteInbox::goHome(const NotebookEntry &note, bool withTag)
{
    NotebookEntry copy;
    NotebookEntryDescription d;
    const QString text = rememberPlainText(note);
    d.setText(!withTag ? text : text.trimmed().isEmpty() ? "#" + m_kind : text + "\n\n#" + m_kind);
    copy.setTitle(note.title());
    copy.setDescription(d);
    copy.setStatus(NotebookEntryStatus::NotActionable);
    if (m_service->addNotebookEntry(&copy, m_service->defaultNotesNotebook().id()) != NotebookServiceResult::Success)
        return NotebookEntry();
    const NotebookEntry written = m_service->notebookEntry(copy.id());
    return written.isValid() ? written : copy;
}

void NoteInbox::leaveFolder(QString *log)
{
    const QString key = "inbox/" + m_kind;
    const NotebookId folder(m_settings.value(key).toString());
    if (folder.toString().isEmpty())
        return;
    if (!m_service->notebook(folder).isValid()) { // deleted by the user
        m_settings.remove(key);
        return;
    }
    const QSet<QString> linked = linkedEntries();
    NotebookEntryFilter f;
    f.setParentNotebookId(folder);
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
        // whose answer got lost could be sent twice.
        const QString oldKey = stateKey(e.id().toString());
        QVariantMap state = m_settings.value(oldKey).toMap();
        const bool known = state.value("created").toString() == ttFormatDate(e.creationDateTime());
        const NotebookEntry copy = goHome(e, e.status() != NotebookEntryStatus::Completed && !isMarked(rememberPlainText(e)));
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
        if (!remove(e)) { // never two of them
            m_service->deleteNotebookEntry(copy.id());
            m_settings.remove(newKey);
        }
    }
    const QString name = m_service->notebook(folder).name(), told = "inboxFiles/" + m_kind;
    removeEmptyFolder(m_service, key);
    m_settings.sync();
    if (!m_settings.contains(key)) {
        m_settings.remove(told);
        m_settings.remove("inboxNamed/" + m_kind);
        m_settings.remove("inboxBrought/" + m_kind);
        *log += QString("The folder %1 is no longer needed and was removed.\n").arg(name);
    } else if (files > 0 && m_settings.value(told).toInt() != files) {
        m_settings.setValue(told, files);
        *log += QString("%1 entries with attachments stay in the folder %2, because only you can move them.\n").arg(files).arg(name);
    }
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
    f.setParentNotebookId(m_service->defaultNotesNotebook().id());
    const QList<NotebookEntry> entries = m_service->notebookEntries(f);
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
        if (!tagged || n.title.isEmpty() || isMarked(n.text))
            continue;
        const QString created = ttFormatDate(e.creationDateTime()), hash = hashOf(n);
        QVariantMap state = m_settings.value(stateKey(id)).toMap();
        if (state.value("created").toString() != created
                || (state.contains("sent") && state.value("hash").toString() != hash))
            state.clear();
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
    if (m_settings.contains("inbox/" + m_kind)) // something may still wait in the old folder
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
    d.setText(mark + "\n\n" + now.text);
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
