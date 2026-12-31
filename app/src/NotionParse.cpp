// SPDX-License-Identifier: MIT
#include "NotionParse.h"

#include <QCryptographicHash>
#include <QRegExp>
#include <QStringList>
#include <QVariantList>

QString notionParent(const QVariantMap &m)
{
    const QVariantMap parent = m.value("parent").toMap();
    static const char *const kinds[][2] = { { "database_id", "d:" }, { "data_source_id", "s:" }, { "page_id", "p:" }, { "block_id", "b:" } };
    for (int i = 0; i < 4; ++i)
        if (parent.contains(kinds[i][0])) // a row names both its data source and its database
            return kinds[i][1] + parent.value(kinds[i][0]).toString();
    return QString();
}

QString notionTitle(const QVariantMap &m)
{
    QString title;
    const QVariantList parts = m.value("title").toList();
    for (int i = 0; i < parts.size(); ++i)
        title += parts.at(i).toMap().value("plain_text").toString();
    title = title.simplified();
    return title.isEmpty() ? QString("Untitled") : title;
}

NotionPage notionParsePage(const QVariantMap &m)
{
    NotionPage p;
    if (m.value("object").toString() != QLatin1String("page"))
        return p;
    p.id = m.value("id").toString();
    p.edited = m.value("last_edited_time").toString();
    p.trashed = m.value("in_trash").toBool();
    p.created = m.value("created_time").toString();
    p.parent = notionParent(m);
    // The title property has another name in every database.
    const QVariantMap properties = m.value("properties").toMap();
    for (QVariantMap::const_iterator it = properties.constBegin(); it != properties.constEnd(); ++it) {
        const QVariantMap property = it.value().toMap();
        if (property.value("type").toString() != QLatin1String("title"))
            continue;
        const QVariantList parts = property.value("title").toList();
        for (int i = 0; i < parts.size(); ++i)
            p.title += parts.at(i).toMap().value("plain_text").toString();
    }
    p.title = p.title.simplified();
    if (p.title.isEmpty())
        p.title = "Untitled";
    return p;
}

static QString attribute(const QString &tag, const char *name)
{
    QRegExp r(QString("\\s%1=\"([^\"]*)\"").arg(name));
    return r.indexIn(tag) >= 0 ? r.cap(1) : QString();
}

// What a tag such as <br> or <mention-date start="..."/> stands for in plain text.
static QString tagText(const QString &tag)
{
    const bool closing = tag.startsWith("</");
    const QString name = tag.mid(closing ? 2 : 1).section(QRegExp("[\\s/>]"), 0, 0).toLower();
    if (name == "br")
        return "\n";
    if (closing)
        return name == "td" ? " | " : name == "tr" ? "\n" : "";
    if (name == "mention-date" || name == "date") {
        QString s = attribute(tag, "start");
        const QString time = attribute(tag, "startTime"), end = attribute(tag, "end");
        if (!time.isEmpty())
            s += " " + time;
        return end.isEmpty() ? s : s + QString::fromUtf8(" \xE2\x80\x93 ") + end;
    }
    if (name == "page" || name == "database")
        return QString::fromUtf8("\xC2\xBB ");
    if (name == "unknown")
        return "[" + attribute(tag, "alt") + "]";
    if (name == "image" || name == "audio" || name == "video" || name == "file" || name == "pdf")
        return "[" + name + "] ";
    return QString();
}

// End of a "[...]" or "(...)" starting at pos, -1 if it is not closed.
static int closingBracket(const QString &s, int pos)
{
    const QChar open = s.at(pos), close = open == QLatin1Char('[') ? QLatin1Char(']') : QLatin1Char(')');
    int depth = 0;
    for (int i = pos; i < s.size(); ++i) {
        if (s.at(i) == QLatin1Char('\\'))
            ++i;
        else if (s.at(i) == open)
            ++depth;
        else if (s.at(i) == close && --depth == 0)
            return i;
    }
    return -1;
}

void NotionText::add(const QString &s, int start, int end, Origin o, int tokenId)
{
    text += s;
    for (int i = 0; i < s.size(); ++i) {
        from << start;
        to << end;
        origin << char(o);
        token << tokenId;
    }
}

namespace {

// Notion escapes every special character that is not markup.
struct Inline {
    const QString &s;
    NotionText out;
    int tokens;
    int locked; // token of the mention or page link we are in, else 0

    explicit Inline(const QString &source) : s(source), tokens(0), locked(0) {}

    void plain(int from, int to, const QString &c)
    {
        out.add(c, from, to, locked ? NotionText::Generated : NotionText::Plain, locked);
    }
    void generated(const QString &t, int from, int to)
    {
        out.special = true;
        out.add(t, from, to, NotionText::Generated, locked ? locked : ++tokens);
    }
    void tag(int from, int to);
    void run(int from, int end);
};

void Inline::tag(int from, int to)
{
    const QString t = s.mid(from, to - from);
    const QString text = tagText(t);
    out.special = true;
    const bool opens = !t.startsWith("</") && !t.endsWith("/>")
        && (t.startsWith("<mention") || t.startsWith("<page") || t.startsWith("<database"));
    if (opens)
        locked = ++tokens;
    if (!text.isEmpty())
        generated(text, from, to);
    if (t.startsWith("</"))
        locked = 0;
}

void Inline::run(int i, int end)
{
    for (; i < end; ++i) {
        const QChar c = s.at(i);
        if (c == QLatin1Char('\\') && i + 1 < end) {
            plain(i, i + 2, s.mid(i + 1, 1));
            ++i;
        } else if (c == QLatin1Char('*') || c == QLatin1Char('$')) {
            continue;
        } else if (c == QLatin1Char('~') && s.mid(i, 2) == QLatin1String("~~")) {
            ++i;
        } else if (c == QLatin1Char('`')) {
            const int close = s.indexOf(QLatin1Char('`'), i + 1);
            if (close < 0 || close >= end) {
                plain(i, i + 1, s.mid(i, 1));
                continue;
            }
            for (int k = i + 1; k < close; ++k)
                out.add(s.mid(k, 1), k, k + 1, locked ? NotionText::Generated : NotionText::Raw, locked);
            i = close;
        } else if (c == QLatin1Char('<')) {
            const int close = s.indexOf(QLatin1Char('>'), i);
            if (close < 0 || close >= end) {
                plain(i, i + 1, s.mid(i, 1));
                continue;
            }
            tag(i, close + 1);
            i = close;
        } else if (c == QLatin1Char('[') || (c == QLatin1Char('!') && s.mid(i + 1, 1) == QLatin1String("["))) {
            const bool image = c == QLatin1Char('!');
            const int open = image ? i + 1 : i;
            const int close = closingBracket(s, open);
            if (close < 0 || close >= end) {
                plain(i, i + 1, s.mid(i, 1));
                continue;
            }
            const int urlEnd = close + 1 < end && s.at(close + 1) == QLatin1Char('(') ? closingBracket(s, close + 1) : -1;
            if (s.mid(open + 1, 1) == QLatin1String("^")) {
                generated(" (" + s.mid(open + 2, close - open - 2) + ")", i, close + 1);
                i = close;
            } else if (urlEnd < 0 || urlEnd >= end) {
                if (image)
                    plain(i, i + 1, "!");
                plain(open, open + 1, "[");
                run(open + 1, close);
                plain(close, close + 1, "]");
                i = close;
            } else if (image) {
                // The address of an uploaded image is only valid for an hour.
                generated("[image] ", i, open + 1);
                run(open + 1, close);
                i = urlEnd;
            } else {
                const int start = out.text.size();
                out.special = true;
                run(open + 1, close);
                const QString url = s.mid(close + 2, urlEnd - close - 2).remove(QLatin1Char('\\'));
                if (url.startsWith("http") && out.text.mid(start) != url)
                    generated(" (" + url + ")", close, urlEnd + 1);
                else if (url.startsWith("http")) // the text is the address: changing one alone would be wrong
                    for (int k = start; k < out.text.size(); ++k)
                        out.origin[k] = char(NotionText::Generated);
                i = urlEnd;
            }
        } else {
            plain(i, i + 1, s.mid(i, 1));
        }
    }
}

} // namespace

static NotionText inlineText(const QString &s, int from, int end)
{
    Inline in(s);
    in.run(from, end);
    return in.out;
}

static const char *kOpen = "\xE2\x98\x90 ";
static const char *kDone = "\xE2\x98\x91 ";
static const char *kBullet = "\xE2\x80\xA2 ";

// One line of markdown, which becomes several lines of text if it holds <br>.
static void addLine(const QString &md, int start, int end, QList<NotionLine> *out)
{
    NotionLine l;
    l.start = l.blockStart = start;
    l.end = l.blockEnd = end;
    int from = start, to = end;
    while (from < to && md.at(from) == QLatin1Char('\t'))
        ++from;
    l.depth = from - start;
    l.prefix = from;
    // Block attributes, e.g. {color="red" toggle="true"}; a "{" typed by the user is escaped.
    QRegExp attributes("\\s*\\{([A-Za-z-]+=\"[^\"]*\"\\s*)+\\}\\s*$");
    const int at = attributes.indexIn(md.mid(from, to - from));
    if (at >= 0)
        to = from + at;
    const QString s = md.mid(from, to - from);
    QRegExp heading("^#{1,6}\\s+");
    if (heading.indexIn(s) == 0) {
        from += heading.matchedLength();
    } else if (s.startsWith("- [ ]") || s.startsWith("- [x]")) {
        l.mark = QString::fromUtf8(s.at(3) == QLatin1Char('x') ? kDone : kOpen);
        from += 5;
        while (from < to && md.at(from).isSpace())
            ++from;
        while (to > from && md.at(to - 1).isSpace())
            --to;
    } else if (s.startsWith("- ")) {
        l.mark = QString::fromUtf8(kBullet);
        from += 2;
    } else if (s.startsWith("> ")) {
        from += 2;
    }
    l.opensBlock = s.startsWith("<summary");

    const NotionText whole = inlineText(md, from, to);
    int begin = 0;
    l.bodyStart = from;
    for (;;) {
        const int br = whole.text.indexOf(QLatin1Char('\n'), begin);
        const int stop = br < 0 ? whole.text.size() : br;
        l.body = NotionText();
        l.body.special = whole.special;
        l.body.text = whole.text.mid(begin, stop - begin);
        l.body.from = whole.from.mid(begin, stop - begin);
        l.body.to = whole.to.mid(begin, stop - begin);
        l.body.origin = whole.origin.mid(begin, stop - begin);
        l.body.token = whole.token.mid(begin, stop - begin);
        l.bodyEnd = br < 0 ? to : whole.from.at(br);
        l.part = begin > 0 || br >= 0;
        l.text = (begin ? QString() : QString(l.depth * 2, QLatin1Char(' ')) + l.mark) + l.body.text;
        *out << l;
        if (br < 0)
            break;
        begin = br + 1;
        l.bodyStart = whole.to.at(br);
        l.mark.clear();
        l.prefix = -1;
    }
}

static NotionLine fixedLine(const QString &text, int start, int end)
{
    NotionLine l;
    l.kind = NotionLine::Fixed;
    l.text = text;
    l.start = l.blockStart = start;
    l.end = l.blockEnd = end;
    return l;
}

// A table row becomes one line: "cell | cell".
static QString tableText(const QString &table)
{
    QStringList rows;
    const QString flat = QString(table).replace("<br>", " ").simplified();
    const QStringList parts = inlineText(flat, 0, flat.size()).text.split('\n');
    for (int i = 0; i < parts.size(); ++i) {
        QString row = parts.at(i).simplified();
        if (row.endsWith("|"))
            row.chop(1);
        if (!row.trimmed().isEmpty())
            rows << row.trimmed();
    }
    return rows.join("\n");
}

QList<NotionLine> notionLines(const QString &markdown)
{
    // Lines that only hold a tag for the layout, e.g. <columns>, leave nothing behind.
    QRegExp layout("^\\s*</?[A-Za-z_-]+(\\s[^>]*)?>\\s*$");
    QRegExp content("^\\s*<(br|empty-block|page|database|unknown|mention|date|image|audio|video|file|pdf)");
    const QStringList lines = markdown.split('\n');
    QList<int> starts;
    for (int i = 0, pos = 0; i < lines.size(); pos += lines.at(i).size() + 1, ++i)
        starts << pos;
    QList<NotionLine> out;
    for (int i = 0; i < lines.size(); ++i) {
        const QString trimmed = lines.at(i).trimmed();
        const int first = i;
        int tabs = 0;
        while (lines.at(i).mid(tabs, 1) == QLatin1String("\t"))
            ++tabs;
        const int before = out.size();
        if (trimmed.startsWith("```")) {
            QString fence = "```";
            while (trimmed.startsWith(fence + "`"))
                fence += "`";
            for (++i; i < lines.size() && lines.at(i).trimmed() != fence; ++i) {
                int skip = 0;
                while (skip < tabs && lines.at(i).mid(skip, 1) == QLatin1String("\t"))
                    ++skip;
                NotionLine l;
                l.kind = NotionLine::Code;
                l.text = lines.at(i).mid(skip);
                l.start = starts.at(i);
                l.end = l.bodyEnd = l.start + lines.at(i).size();
                l.bodyStart = l.start + skip;
                out << l;
            }
        } else if (trimmed == QLatin1String("$$")) {
            for (++i; i < lines.size() && lines.at(i).trimmed() != QLatin1String("$$"); ++i)
                out << fixedLine(lines.at(i).trimmed(), 0, 0);
        } else if (trimmed.startsWith("<table") && !trimmed.startsWith("<table_of_contents")) {
            QStringList table;
            for (; i < lines.size(); ++i) {
                table << lines.at(i);
                if (lines.at(i).contains("</table>"))
                    break;
            }
            const QStringList rows = tableText(table.join("\n")).split('\n');
            for (int r = 0; r < rows.size(); ++r)
                out << fixedLine(rows.at(r), 0, 0);
        } else if (trimmed.startsWith("<empty-block")) {
            out << fixedLine(QString(), 0, 0);
        } else if (layout.exactMatch(trimmed) && content.indexIn(trimmed) != 0) {
            continue;
        } else {
            addLine(markdown, starts.at(i), starts.at(i) + lines.at(i).size(), &out);
            continue;
        }
        // Everything between the first and last line of a code block, table or formula belongs together.
        const int last = qMin(i, lines.size() - 1);
        for (int k = before; k < out.size(); ++k) {
            NotionLine &l = out[k];
            l.depth = tabs;
            l.blockStart = starts.at(first);
            l.blockEnd = starts.at(last) + lines.at(last).size();
            if (l.kind == NotionLine::Fixed) {
                l.start = l.blockStart;
                l.end = l.blockEnd;
            }
        }
    }
    return out;
}

QString notionMarkdownToText(const QString &markdown)
{
    const QList<NotionLine> lines = notionLines(markdown);
    QStringList out;
    for (int i = 0; i < lines.size(); ++i)
        out << lines.at(i).text;
    QString text = out.join("\n");
    while (!text.isEmpty() && text.at(text.size() - 1).isSpace())
        text.chop(1);
    return text;
}

static const char *kMark = "\xE2\x80\x94 Notion";

QString notionNoteText(const QString &pageText)
{
    return QString::fromUtf8(kMark) + "\n\n" + pageText;
}

QString notionPageText(const QString &noteText)
{
    const QString mark = QString::fromUtf8(kMark);
    const int at = noteText.startsWith(mark) ? 0 : noteText.lastIndexOf(mark);
    if (at < 0 || !noteText.mid(noteText.lastIndexOf('\n', at) + 1, at - noteText.lastIndexOf('\n', at) - 1).trimmed().isEmpty())
        return noteText;
    const QString after = noteText.mid(at + mark.size());
    if (!after.isEmpty() && after.at(0).isLetterOrNumber())
        return noteText;
    return noteText.left(at) + "\n" + after;
}

static QString sha1(const QString &s)
{
    return QString::fromLatin1(QCryptographicHash::hash(s.toUtf8(), QCryptographicHash::Sha1).toHex());
}

QString notionOldHash(const QString &title, const QString &noteText)
{
    return sha1(title.simplified() + QChar(0x1f) + noteText.simplified());
}

QString notionOldNoteText(const QString &pageText)
{
    return pageText + "\n\n" + QString::fromUtf8(kMark);
}

QString notionHash(const QString &title, const QString &noteText)
{
    return sha1(title.simplified() + QChar(0x1f) + notionPageText(noteText).simplified());
}
