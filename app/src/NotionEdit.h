// SPDX-License-Identifier: MIT
#ifndef NOTIONEDIT_H
#define NOTIONEDIT_H

#include <QList>
#include <QPair>
#include <QString>

typedef QPair<QString, QString> NotionReplacement; // old markdown, new markdown

// Finds what to replace in a page's markdown so that it reads like the text
// edited on the phone. Lines that were not edited are left out, so that their
// formatting stays. Every old text occurs exactly once in the page; the
// replacements are to be made in order. Spacing and empty lines do not count.
// Returns why the edit cannot be sent, empty if it can. If only spacing
// differs, the list is empty.
QString notionMerge(const QString &markdown, const QString &phoneText, QList<NotionReplacement> *out);

// Markdown for a page that is empty so far.
QString notionFromText(const QString &phoneText);

// True if both read the same apart from spacing and empty lines.
bool notionSameText(const QString &a, const QString &b);

#endif
