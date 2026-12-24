// SPDX-License-Identifier: MIT
#include "NotionParse.h"

#include <QRegExp>
#include <QStringList>
#include <QVariantList>

NotionPage notionParsePage(const QVariantMap &m)
{
    NotionPage p;
    if (m.value("object").toString() != QLatin1String("page"))
        return p;
    p.id = m.value("id").toString();
    p.edited = m.value("last_edited_time").toString();
    p.trashed = m.value("in_trash").toBool();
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

// Notion escapes every special character that is not markup.
static QString inlineText(const QString &s)
{
    QString out;
    for (int i = 0; i < s.size(); ++i) {
        const QChar c = s.at(i);
        if (c == QLatin1Char('\\') && i + 1 < s.size()) {
            out += s.at(++i);
        } else if (c == QLatin1Char('*')) {
            continue;
        } else if (c == QLatin1Char('~') && s.mid(i, 2) == QLatin1String("~~")) {
            ++i;
        } else if (c == QLatin1Char('$')) {
            continue;
        } else if (c == QLatin1Char('`')) {
            const int end = s.indexOf(QLatin1Char('`'), i + 1);
            if (end < 0) {
                out += c;
                continue;
            }
            out += s.mid(i + 1, end - i - 1);
            i = end;
        } else if (c == QLatin1Char('<')) {
            const int end = s.indexOf(QLatin1Char('>'), i);
            if (end < 0) {
                out += c;
                continue;
            }
            out += tagText(s.mid(i, end - i + 1));
            i = end;
        } else if (c == QLatin1Char('[')) {
            const bool image = i > 0 && s.at(i - 1) == QLatin1Char('!') && (i < 2 || s.at(i - 2) != QLatin1Char('\\'));
            const int end = closingBracket(s, i);
            if (end < 0) {
                out += c;
                continue;
            }
            const QString label = s.mid(i + 1, end - i - 1);
            const int urlEnd = end + 1 < s.size() && s.at(end + 1) == QLatin1Char('(') ? closingBracket(s, end + 1) : -1;
            if (label.startsWith(QLatin1Char('^'))) {
                out += " (" + label.mid(1) + ")";
                i = end;
            } else if (urlEnd < 0) {
                out += "[" + inlineText(label) + "]";
                i = end;
            } else if (image) {
                // The address of an uploaded image is only valid for an hour.
                out.chop(1);
                out += "[image] " + inlineText(label);
                i = urlEnd;
            } else {
                const QString text = inlineText(label), url = s.mid(end + 2, urlEnd - end - 2).remove(QLatin1Char('\\'));
                out += url.startsWith("http") && text != url ? text + " (" + url + ")" : text;
                i = urlEnd;
            }
        } else {
            out += c;
        }
    }
    return out;
}

static QString lineText(const QString &line)
{
    int depth = 0;
    while (depth < line.size() && line.at(depth) == QLatin1Char('\t'))
        ++depth;
    QString s = line.mid(depth);
    // Block attributes, e.g. {color="red" toggle="true"}; a "{" typed by the user is escaped.
    s.remove(QRegExp("\\s*\\{([A-Za-z-]+=\"[^\"]*\"\\s*)+\\}\\s*$"));
    QString mark;
    QRegExp heading("^#{1,6}\\s+");
    if (heading.indexIn(s) == 0) {
        s = s.mid(heading.matchedLength());
    } else if (s.startsWith("- [ ]")) {
        mark = QString::fromUtf8("\xE2\x98\x90 ");
        s = s.mid(5).trimmed();
    } else if (s.startsWith("- [x]")) {
        mark = QString::fromUtf8("\xE2\x98\x91 ");
        s = s.mid(5).trimmed();
    } else if (s.startsWith("- ")) {
        mark = QString::fromUtf8("\xE2\x80\xA2 ");
        s = s.mid(2);
    } else if (s.startsWith("> ")) {
        s = s.mid(2);
    }
    return QString(depth * 2, QLatin1Char(' ')) + mark + inlineText(s);
}

// A table row becomes one line: "cell | cell".
static QString tableText(const QString &table)
{
    QStringList rows;
    const QStringList parts = inlineText(QString(table).replace("<br>", " ").simplified()).split('\n');
    for (int i = 0; i < parts.size(); ++i) {
        QString row = parts.at(i).simplified();
        if (row.endsWith("|"))
            row.chop(1);
        if (!row.trimmed().isEmpty())
            rows << row.trimmed();
    }
    return rows.join("\n");
}

QString notionMarkdownToText(const QString &markdown)
{
    // Lines that only hold a tag for the layout, e.g. <columns>, leave nothing behind.
    QRegExp layout("^\\s*</?[A-Za-z_-]+(\\s[^>]*)?>\\s*$");
    QRegExp content("^\\s*<(br|empty-block|page|database|unknown|mention|date|image|audio|video|file|pdf)");
    const QStringList lines = markdown.split('\n');
    QStringList out;
    for (int i = 0; i < lines.size(); ++i) {
        const QString trimmed = lines.at(i).trimmed();
        if (trimmed.startsWith("```")) {
            int tabs = 0;
            while (lines.at(i).mid(tabs, 1) == QLatin1String("\t"))
                ++tabs;
            QString fence = "```";
            while (trimmed.startsWith(fence + "`"))
                fence += "`";
            for (++i; i < lines.size() && lines.at(i).trimmed() != fence; ++i) {
                int skip = 0;
                while (skip < tabs && lines.at(i).mid(skip, 1) == QLatin1String("\t"))
                    ++skip;
                out << lines.at(i).mid(skip);
            }
        } else if (trimmed == QLatin1String("$$")) {
            for (++i; i < lines.size() && lines.at(i).trimmed() != QLatin1String("$$"); ++i)
                out << lines.at(i).trimmed();
        } else if (trimmed.startsWith("<table") && !trimmed.startsWith("<table_of_contents")) {
            QStringList table;
            for (; i < lines.size(); ++i) {
                table << lines.at(i);
                if (lines.at(i).contains("</table>"))
                    break;
            }
            out << tableText(table.join("\n"));
        } else if (trimmed.startsWith("<empty-block")) {
            out << QString();
        } else if (layout.exactMatch(trimmed) && content.indexIn(trimmed) != 0) {
            continue;
        } else {
            out << lineText(lines.at(i));
        }
    }
    QString text = out.join("\n");
    while (!text.isEmpty() && text.at(text.size() - 1).isSpace())
        text.chop(1);
    return text;
}
