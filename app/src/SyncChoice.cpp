// SPDX-License-Identifier: MIT
#include "SyncChoice.h"

#include <QSettings>
#include <QVariantMap>
#include <bb/pim/notebook/Notebook>
#include <bb/pim/notebook/NotebookEntryFilter>

using namespace bb::pim::notebook;

bool SyncChoice::allows(const QStringList &way) const
{
    for (int i = 0; i < way.size(); ++i) {
        if (off.contains(way.at(i)))
            return false;
        if (on.contains(way.at(i)))
            return true;
    }
    return automatic;
}

SyncChoice SyncChoice::load(const QString &kind)
{
    SyncChoice c;
    const QVariantMap m = QSettings().value("choice/" + kind).toMap();
    if (m.isEmpty())
        return c;
    c.automatic = m.value("auto").toBool();
    c.on = m.value("on").toStringList().toSet();
    c.off = m.value("off").toStringList().toSet();
    return c;
}

void SyncChoice::save(const QString &kind) const
{
    QVariantMap m;
    m.insert("auto", automatic);
    m.insert("on", QStringList(on.toList()));
    m.insert("off", QStringList(off.toList()));
    QSettings s;
    s.setValue("choice/" + kind, m);
    s.setValue("choiceDrop/" + kind, true);
    s.remove("choiceAsk/" + kind);
    s.sync();
}

bool choicePending(const QString &kind)
{
    return QSettings().value("choiceAsk/" + kind).toBool();
}

void askForChoice(const QString &kind)
{
    QSettings s;
    if (!s.contains("choice/" + kind))
        s.setValue("choiceAsk/" + kind, true);
}

QStringList knownLists(const QString &kind)
{
    return QSettings().value("choiceLists/" + kind).toStringList();
}

void setKnownLists(const QString &kind, const QStringList &lists)
{
    QSettings().setValue("choiceLists/" + kind, lists);
}

void removeEmptyFolder(NotebookService *service, const QString &key)
{
    QSettings s;
    const NotebookId id(s.value(key).toString());
    NotebookEntryFilter f;
    f.setParentNotebookId(id);
    if (id.toString().isEmpty() || !service->notebook(id).isValid() || !service->notebookEntries(f).isEmpty())
        return;
    if (service->deleteNotebook(id) == NotebookServiceResult::Success)
        s.remove(key);
}
