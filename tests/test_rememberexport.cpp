// SPDX-License-Identifier: MIT
#include "RememberExport.h"
#include "RememberStore.h"
#include "check.h"

using namespace bb::pim::notebook;

QString rememberPlainText(const NotebookEntry &entry) { return entry.description().text(); }

int main()
{
    NotebookService remember;
    int entries = -1, files = -1;
    const QDateTime made(QDate(2026, 12, 30), QTime(7, 5));
    CHECK(rememberExport(&remember, made, &entries, &files).isEmpty());
    CHECK(entries == 0 && files == 0);

    remember.books["1"].m_name = QString::fromUtf8("Teendők");
    NotebookEntry task;
    task.setTitle("50% & %1");
    task.setDueDateTime(made);
    task.setStatus(NotebookEntryStatus::Completed);
    task.m_attachments << 1 << 2;
    remember.addNotebookEntry(&task, NotebookId("1"));
    NotebookEntry note;
    note.setTitle("Note");
    note.setStatus(NotebookEntryStatus::NotActionable);
    NotebookEntryDescription d;
    d.setText(QString::fromUtf8("első\nmásodik"));
    note.setDescription(d);
    remember.addNotebookEntry(&note, NotebookId("2"));

    const QString text = QString::fromUtf8(rememberExport(&remember, made, &entries, &files).mid(3));
    CHECK(entries == 2 && files == 2);
    CHECK(text.contains(QString::fromUtf8("##### Teendők (1)\n\n[x] 50% & %1\nDue: 2026-12-30 07:05\nAttachments not saved: 2\n")));
    CHECK(text.contains(QString::fromUtf8("\nNote\nelső\nmásodik\n")));
    CHECK(remember.entries.size() == 2);
    return result("rememberexport");
}
