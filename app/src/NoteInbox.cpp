// SPDX-License-Identifier: MIT
#include "NoteInbox.h"
#include "RememberStore.h"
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

static NewNote read(const NotebookEntry &entry)
{
    NewNote n;
    n.entry = entry.id().toString();
    n.title = entry.title().simplified();
    n.text = rememberPlainText(entry).trimmed();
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
    const QString key = "inbox/" + m_kind, name = QString::fromUtf8(m_name), stored = m_settings.value(key).toString();
    if (!stored.isEmpty()) {
        Notebook nb = m_service->notebook(NotebookId(stored));
        if (nb.isValid()) {
            if (nb.name() != name && !m_settings.contains("inboxNamed/" + m_kind)) { // its name up to 0.11.0
                nb.setName(name);
                m_service->updateNotebook(nb);
            }
            m_settings.setValue("inboxNamed/" + m_kind, true); // from now on the user may name it
            return;
        }
    }
    Notebook nb;
    nb.setName(name);
    const NotebookServiceResult::Type r = m_service->addNotebook(&nb, m_service->defaultNotebook().id().accountKey());
    if (r != NotebookServiceResult::Success) {
        *log += QString("Could not create the folder: %1 (error %2)\n").arg(name).arg(int(r));
        return;
    }
    m_settings.setValue(key, nb.id().toString());
    m_settings.setValue("inboxNamed/" + m_kind, true);
    *log += "New folder: " + name + "\n";
}

NotebookId NoteInbox::folder() const
{
    const NotebookId id(m_settings.value("inbox/" + m_kind).toString());
    return !id.toString().isEmpty() && m_service->notebook(id).isValid() ? id : m_service->defaultNotesNotebook().id();
}

bool NoteInbox::mustBring() const
{
    return !m_settings.contains("inboxBrought/" + m_kind)
        && folder().toString() != m_service->defaultNotesNotebook().id().toString();
}

void NoteInbox::brought()
{
    m_settings.setValue("inboxBrought/" + m_kind, true);
}

NotebookEntry NoteInbox::bring(const NotebookEntry &note)
{
    NotebookEntry copy;
    NotebookEntryDescription d;
    d.setText(rememberPlainText(note));
    copy.setTitle(note.title());
    copy.setDescription(d);
    copy.setStatus(NotebookEntryStatus::NotCompleted);
    if (m_service->addNotebookEntry(&copy, folder()) != NotebookServiceResult::Success)
        return NotebookEntry();
    const NotebookEntry written = m_service->notebookEntry(copy.id());
    return written.isValid() ? written : copy;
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
    const QString folder = m_settings.value("inbox/" + m_kind).toString();
    if (folder.isEmpty())
        return out;
    const QSet<QString> linked = linkedEntries();
    NotebookEntryFilter f;
    f.setParentNotebookId(NotebookId(folder));
    const QList<NotebookEntry> entries = m_service->notebookEntries(f);
    QSet<QString> here;
    for (int i = 0; i < entries.size(); ++i) {
        const NotebookEntry e = m_service->notebookEntry(entries.at(i).id());
        const QString id = entries.at(i).id().toString();
        here.insert(stateKey(id).section('/', 1));
        if (!e.isValid() || linked.contains(id) || e.status() == NotebookEntryStatus::Completed)
            continue;
        NewNote n = read(e);
        // A note of a service that was moved here is not a new one.
        if (n.title.isEmpty() || n.text.startsWith(QString::fromUtf8("\xE2\x80\x94 Notion"))
                || n.text.startsWith(QString::fromUtf8("\xE2\x80\x94 iCloud")))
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
