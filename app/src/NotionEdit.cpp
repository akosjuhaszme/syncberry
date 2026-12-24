// SPDX-License-Identifier: MIT
#include "NotionEdit.h"
#include "NotionParse.h"

#include <QStringList>
#include <QVector>

static const int kMaxCells = 250000;    // of the table for comparing lines
static const int kMaxReplacements = 100; // Notion's limit for one request

static const char *kLongLoss = "most of the text is gone on the phone";
static const char *kSpecial = "the changed line holds a link, a mention, an image or a table";

namespace {

struct Edit {
    int from, to;
    QString text;
    Edit(int f, int t, const QString &s) : from(f), to(t), text(s) {}
};

bool operator<(const Edit &a, const Edit &b)
{
    return a.from < b.from || (a.from == b.from && a.to < b.to);
}

// The marks SyncBerry shows, and "- " or "* " as typed on the phone.
QString splitMark(const QString &line, QString *body)
{
    const QString s = line.simplified();
    const ushort c = s.isEmpty() ? 0 : s.at(0).unicode();
    if (c == 0x2610 || c == 0x2611 || c == 0x2022) {
        *body = s.mid(1).trimmed();
        return QString(s.at(0)) + " ";
    }
    if (s.startsWith("- ") || s.startsWith("* ")) {
        *body = s.mid(2);
        return QString(QChar(0x2022)) + " ";
    }
    *body = s;
    return QString();
}

QString normalized(const QString &line)
{
    QString body;
    const QString mark = splitMark(line, &body);
    return mark + body;
}

QStringList normalizedLines(const QString &text)
{
    QStringList out;
    const QStringList lines = text.split('\n');
    for (int i = 0; i < lines.size(); ++i) {
        const QString n = normalized(lines.at(i));
        if (!n.isEmpty())
            out << n;
    }
    return out;
}

QString markdownMark(const QString &mark)
{
    if (mark.isEmpty())
        return QString();
    return mark.at(0).unicode() == 0x2610 ? "- [ ] " : mark.at(0).unicode() == 0x2611 ? "- [x] " : "- ";
}

QString escaped(const QString &s)
{
    QString out;
    for (int i = 0; i < s.size(); ++i) {
        if (QString("\\*~`$[]<>{}|^").contains(s.at(i)))
            out += QLatin1Char('\\');
        out += s.at(i);
    }
    return out;
}

QString asMarkdown(const QString &line)
{
    QString body;
    const QString mark = splitMark(line, &body);
    return markdownMark(mark) + escaped(body);
}

// The characters of a line without surplus spaces, as normalized() has them.
NotionText compact(const NotionText &t)
{
    NotionText out;
    out.special = t.special;
    for (int i = 0; i < t.text.size(); ++i) {
        const bool space = t.text.at(i).isSpace();
        if (space && (out.text.isEmpty() || out.text.at(out.text.size() - 1) == QLatin1Char(' '))) {
            if (!out.text.isEmpty() && out.to.last() == t.from.at(i) && t.origin.at(i) == out.origin.last())
                out.to.last() = t.to.at(i);
            continue;
        }
        out.add(space ? QString(" ") : t.text.mid(i, 1), t.from.at(i), t.to.at(i),
                NotionText::Origin(t.origin.at(i)), t.token.at(i));
    }
    while (out.text.endsWith(' ')) {
        out.text.chop(1);
        out.from.removeLast();
        out.to.removeLast();
        out.origin.removeLast();
        out.token.removeLast();
    }
    return out;
}

// Replaces only the changed characters, so that formatting elsewhere in the line stays.
QString changeBody(const QString &markdown, const NotionLine &line, const QString &wanted, QList<Edit> *edits)
{
    const NotionText old = compact(line.body);
    const int oldSize = old.text.size(), newSize = wanted.size();
    int head = 0, tail = 0;
    while (head < oldSize && head < newSize && old.text.at(head) == wanted.at(head))
        ++head;
    while (tail < oldSize - head && tail < newSize - head
           && old.text.at(oldSize - 1 - tail) == wanted.at(newSize - 1 - tail))
        ++tail;
    const int stop = oldSize - tail;
    const QString added = wanted.mid(head, newSize - head - tail);
    if (head == oldSize && tail == 0 && added.isEmpty())
        return QString();

    bool contiguous = true, raw = false;
    for (int i = head; i < stop; ++i) {
        if (old.origin.at(i) == NotionText::Generated)
            return kSpecial;
        contiguous = contiguous && (i == head || (old.from.at(i) == old.to.at(i - 1) && old.origin.at(i) == old.origin.at(head)));
    }
    if (head < stop) {
        raw = old.origin.at(head) == NotionText::Raw;
    } else if (head > 0 && head < oldSize) {
        if (old.token.at(head) && old.token.at(head) == old.token.at(head - 1))
            return kSpecial;
        raw = old.origin.at(head) == NotionText::Raw && old.origin.at(head - 1) == NotionText::Raw
            && old.from.at(head) == old.to.at(head - 1);
    }
    int from, to;
    if (oldSize == 0) {
        from = line.bodyStart;
        to = line.bodyEnd;
        contiguous = !old.special;
    } else if (head < stop) {
        from = old.from.at(head);
        to = old.to.at(stop - 1);
    } else if (head > 0 && old.origin.at(head - 1) != NotionText::Raw) {
        from = to = old.to.at(head - 1);
    } else if (raw) {
        from = to = old.from.at(head);
    } else if (head < oldSize && old.origin.at(head) != NotionText::Raw) {
        from = to = old.from.at(head);
    } else {
        from = to = head > 0 ? old.to.at(head - 1) + 1 : old.from.at(0) - 1; // next to the ` of inline code
    }
    // Formatting around nothing would leave its marks behind as text.
    const QString marks = "*~`$";
    if (added.isEmpty() && from > line.bodyStart && to < line.bodyEnd
            && marks.contains(markdown.at(from - 1)) && marks.contains(markdown.at(to)))
        contiguous = false;
    if (raw && added.contains(QLatin1Char('`')))
        contiguous = false;
    if (contiguous) {
        *edits << Edit(from, to, raw ? added : escaped(added));
        return QString();
    }
    if (old.special || line.part)
        return kSpecial;
    *edits << Edit(line.bodyStart, line.bodyEnd, escaped(wanted));
    return QString();
}

QString changeLine(const QString &markdown, const NotionLine &line, const QString &wanted, QList<Edit> *edits)
{
    if (line.kind == NotionLine::Fixed)
        return kSpecial;
    if (line.kind == NotionLine::Code) {
        if (wanted.contains("```"))
            return "the code holds ```";
        int from = line.bodyStart;
        while (from < line.bodyEnd && markdown.at(from).isSpace())
            ++from; // the phone may have dropped the indentation
        *edits << Edit(from, line.bodyEnd, wanted.trimmed());
        return QString();
    }
    QString body;
    const QString mark = splitMark(wanted, &body);
    if (mark != line.mark) {
        if (line.part || line.opensBlock)
            return "the kind of a line inside a block was changed";
        *edits << Edit(line.prefix, line.bodyStart, markdownMark(mark));
    }
    if (body.isEmpty() && line.body.special)
        return kSpecial;
    return changeBody(markdown, line, body, edits);
}

QString removeLine(const QString &markdown, const NotionLine &line, const NotionLine *next, QList<Edit> *edits)
{
    if (line.kind == NotionLine::Fixed || (line.kind == NotionLine::Text && (line.body.special && !line.part)))
        return "a line with a link, a mention, an image or a table was deleted";
    if (line.opensBlock || line.part)
        return "a line inside a block was deleted";
    // Lines indented deeper belong to this one.
    int below = line.end + 1, depth = 0;
    while (below + depth < markdown.size() && markdown.at(below + depth) == QLatin1Char('\t'))
        ++depth;
    if (line.kind == NotionLine::Text && depth > line.depth && next)
        return "a line with others below it was deleted";
    if (line.end < markdown.size())
        *edits << Edit(line.start, line.end + 1, QString());
    else
        *edits << Edit(qMax(0, line.start - 1), line.end, QString());
    return QString();
}

QString insertLines(const QStringList &added, const NotionLine *previous, const NotionLine *next, QList<Edit> *edits)
{
    if (previous && next && previous->kind == NotionLine::Code && next->kind == NotionLine::Code
            && previous->blockStart == next->blockStart) {
        for (int i = 0; i < added.size(); ++i)
            if (added.at(i).contains("```"))
                return "the code holds ```";
        *edits << Edit(previous->end, previous->end, "\n" + added.join("\n"));
        return QString();
    }
    if (previous && next && previous->blockStart == next->blockStart) {
        if (!previous->part)
            return kSpecial;
        QString text;
        for (int i = 0; i < added.size(); ++i)
            text += "<br>" + escaped(added.at(i).simplified());
        *edits << Edit(previous->bodyEnd, previous->bodyEnd, text);
        return QString();
    }
    if (!previous && next->opensBlock)
        return "a line was added before a toggle";
    const NotionLine &anchor = previous ? *previous : *next;
    const QString tabs(anchor.depth + (previous && previous->opensBlock), QLatin1Char('\t'));
    QString text;
    for (int i = 0; i < added.size(); ++i)
        text += previous ? "\n" + tabs + asMarkdown(added.at(i)) : tabs + asMarkdown(added.at(i)) + "\n";
    const int at = previous ? anchor.blockEnd : anchor.blockStart;
    *edits << Edit(at, at, text);
    return QString();
}

QString applyEdits(const QString &markdown, const QList<Edit> &edits, int from, int to)
{
    QString out;
    int pos = from;
    for (int i = 0; i < edits.size(); ++i) {
        if (edits.at(i).from < from || edits.at(i).to > to)
            continue;
        out += markdown.mid(pos, edits.at(i).from - pos) + edits.at(i).text;
        pos = edits.at(i).to;
    }
    return out + markdown.mid(pos, to - pos);
}

int lineStart(const QString &s, int pos)
{
    return pos > 0 ? s.lastIndexOf(QLatin1Char('\n'), pos - 1) + 1 : 0;
}

int lineEnd(const QString &s, int pos)
{
    const int end = s.indexOf(QLatin1Char('\n'), pos);
    return end < 0 ? s.size() : end;
}

bool isUnique(const QString &s, const QString &part)
{
    const int at = part.trimmed().isEmpty() ? -1 : s.indexOf(part);
    return at >= 0 && s.indexOf(part, at + 1) < 0;
}

// Whole lines around each edit, with as many neighbours as it takes to be unique.
QList<NotionReplacement> replacements(const QString &markdown, const QList<Edit> &edits, const QString &wanted)
{
    QList<QPair<int, int> > ranges;
    for (int i = 0; i < edits.size(); ++i) {
        int from = lineStart(markdown, edits.at(i).from), to = lineEnd(markdown, edits.at(i).to);
        while (!isUnique(markdown, markdown.mid(from, to - from)) && (from > 0 || to < markdown.size())) {
            if (from > 0)
                from = lineStart(markdown, from - 1);
            else
                to = lineEnd(markdown, to + 1);
        }
        while (!ranges.isEmpty() && from <= ranges.last().second) {
            from = qMin(from, ranges.last().first);
            to = qMax(to, ranges.last().second);
            ranges.removeLast();
        }
        ranges << qMakePair(from, to);
    }
    for (int attempt = 0; attempt < 2; ++attempt) {
        QList<NotionReplacement> out;
        QString now = markdown;
        bool good = ranges.size() <= kMaxReplacements;
        for (int i = 0; i < ranges.size() && good; ++i) {
            const int from = ranges.at(i).first, to = ranges.at(i).second;
            const QString old = markdown.mid(from, to - from), fresh = applyEdits(markdown, edits, from, to);
            good = isUnique(now, old);
            now.replace(now.indexOf(old), old.size(), fresh);
            out << qMakePair(old, fresh);
        }
        if (good && now == wanted)
            return out;
        // An earlier replacement made a later one ambiguous: replace all in one go.
        const QPair<int, int> all(ranges.first().first, ranges.last().second);
        ranges.clear();
        ranges << all;
    }
    return QList<NotionReplacement>();
}

} // namespace

bool notionSameText(const QString &a, const QString &b)
{
    return normalizedLines(a) == normalizedLines(b);
}

QString notionFromText(const QString &phoneText)
{
    QStringList out;
    const QStringList lines = normalizedLines(phoneText);
    for (int i = 0; i < lines.size(); ++i)
        out << asMarkdown(lines.at(i));
    return out.join("\n");
}

QString notionMerge(const QString &markdown, const QString &phoneText, QList<NotionReplacement> *out)
{
    out->clear();
    const QList<NotionLine> all = notionLines(markdown);
    QList<int> old; // the lines that are not empty
    QStringList before;
    for (int i = 0; i < all.size(); ++i) {
        const QString n = normalized(all.at(i).text);
        if (!n.isEmpty()) {
            old << i;
            before << n;
        }
    }
    const QStringList after = normalizedLines(phoneText);
    if (before == after)
        return QString();
    if (after.isEmpty() || (before.size() > 2 && after.size() == 1)
            || (before.size() - after.size() > 5 && after.size() * 2 < before.size()))
        return kLongLoss;
    if (before.isEmpty())
        return "the page is empty in Notion";

    int head = 0, tail = 0;
    while (head < before.size() && head < after.size() && before.at(head) == after.at(head))
        ++head;
    while (tail < before.size() - head && tail < after.size() - head
           && before.at(before.size() - 1 - tail) == after.at(after.size() - 1 - tail))
        ++tail;
    const int n = before.size() - head - tail, m = after.size() - head - tail;
    if ((n + 1) * qint64(m + 1) > kMaxCells)
        return "too much was changed at once";
    // Longest common subsequence of the lines in between.
    QVector<quint16> common((n + 1) * (m + 1), 0);
    for (int i = n - 1; i >= 0; --i)
        for (int j = m - 1; j >= 0; --j)
            common[i * (m + 1) + j] = before.at(head + i) == after.at(head + j)
                ? common.at((i + 1) * (m + 1) + j + 1) + 1
                : qMax(common.at((i + 1) * (m + 1) + j), common.at(i * (m + 1) + j + 1));

    QList<Edit> edits;
    int i = 0, j = 0;
    while (i < n || j < m) {
        if (i < n && j < m && before.at(head + i) == after.at(head + j)) {
            ++i;
            ++j;
            continue;
        }
        const int i0 = i, j0 = j;
        while ((i < n || j < m) && !(i < n && j < m && before.at(head + i) == after.at(head + j))) {
            if (j >= m || (i < n && common.at((i + 1) * (m + 1) + j) >= common.at(i * (m + 1) + j + 1)))
                ++i;
            else
                ++j;
        }
        const int pairs = qMin(i - i0, j - j0);
        QString problem;
        for (int k = 0; k < pairs && problem.isEmpty(); ++k)
            problem = changeLine(markdown, all.at(old.at(head + i0 + k)), after.at(head + j0 + k), &edits);
        for (int k = i0 + pairs; k < i && problem.isEmpty(); ++k) {
            const int next = head + k + 1;
            problem = removeLine(markdown, all.at(old.at(head + k)), next < old.size() ? &all.at(old.at(next)) : 0, &edits);
        }
        if (problem.isEmpty() && j > j0 + pairs) {
            const int previous = head + i0 + pairs - 1, next = previous + 1;
            problem = insertLines(after.mid(head + j0 + pairs, j - j0 - pairs),
                                  previous >= 0 ? &all.at(old.at(previous)) : 0,
                                  next < old.size() ? &all.at(old.at(next)) : 0, &edits);
        }
        if (!problem.isEmpty())
            return problem;
    }
    qStableSort(edits);
    for (int k = 1; k < edits.size(); ++k)
        if (edits.at(k).from < edits.at(k - 1).to)
            return "the changes overlap";
    const QString wanted = applyEdits(markdown, edits, 0, markdown.size());
    // Never send anything that would not read exactly like the note on the phone.
    if (!notionSameText(notionMarkdownToText(wanted), phoneText))
        return "the change cannot be expressed in Notion";
    *out = replacements(markdown, edits, wanted);
    return out->isEmpty() ? QString("the changed lines are not unique") : QString();
}
