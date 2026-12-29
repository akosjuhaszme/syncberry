// SPDX-License-Identifier: MIT
#ifndef REMEMBEREXPORT_H
#define REMEMBEREXPORT_H

#include <QByteArray>
#include <QDateTime>
#include <bb/pim/notebook/NotebookService>

// Everything in Remember as one readable text file (UTF-8), folder by folder: a
// safety copy, not meant to be read back by the app. Attachments are only counted.
QByteArray rememberExport(bb::pim::notebook::NotebookService *service, const QDateTime &made,
                          int *entries, int *attachments);

#endif
