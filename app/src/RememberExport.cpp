// SPDX-License-Identifier: MIT
#include "RememberExport.h"
#include "RememberStore.h"

#include <bb/pim/notebook/Notebook>
#include <bb/pim/notebook/NotebookEntryFilter>

using namespace bb::pim::notebook;

QByteArray rememberExport(NotebookService *service, const QDateTime &made, int *entries, int *attachments)
{
    *entries = *attachments = 0;
    QString out;
    const QList<Notebook> folders = service->notebooks();
    for (int i = 0; i < folders.size(); ++i) {
        NotebookEntryFilter filter;
        filter.setParentNotebookId(folders.at(i).id());
        const QList<NotebookEntry> list = service->notebookEntries(filter);
        if (list.isEmpty())
            continue;
        out += "\n##### " + folders.at(i).name() + QString(" (%1)\n").arg(list.size());
        for (int k = 0; k < list.size(); ++k) {
            const NotebookEntry &e = list.at(k);
            ++*entries;
            out += "\n";
            if (e.status() == NotebookEntryStatus::Completed)
                out += "[x] ";
            else if (e.status() == NotebookEntryStatus::NotCompleted)
                out += "[ ] ";
            out += e.title() + "\n";
            if (e.dueDateTime().isValid())
                out += "Due: " + e.dueDateTime().toString("yyyy-MM-dd hh:mm") + "\n";
            const int files = e.attachments().size();
            if (files > 0) {
                *attachments += files;
                out += QString("Attachments not saved: %1\n").arg(files);
            }
            const QString text = rememberPlainText(e).trimmed();
            if (!text.isEmpty())
                out += text + "\n";
        }
    }
    if (*entries == 0)
        return QByteArray();
    // With a byte order mark, so that every editor shows the accents right.
    return QByteArray("\xEF\xBB\xBF") + QString("Remember, %1: %2 entries\n")
        .arg(made.toString("yyyy-MM-dd hh:mm")).arg(*entries).toUtf8() + out.toUtf8();
}
