// SPDX-License-Identifier: MIT
#include "TickTickParse.h"

#include <QCryptographicHash>
#include <QRegExp>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

QDateTime ttParseDate(const QString &s)
{
    if (s.length() < 19)
        return QDateTime();
    QDateTime dt = QDateTime::fromString(s.left(19), "yyyy-MM-ddTHH:mm:ss");
    if (!dt.isValid())
        return QDateTime();
    dt.setTimeSpec(Qt::UTC);
    // Optional ".000" milliseconds, then "+hhmm" / "-hhmm" / "Z".
    int pos = 19;
    if (pos < s.length() && s.at(pos) == QLatin1Char('.')) {
        ++pos;
        while (pos < s.length() && s.at(pos).isDigit())
            ++pos;
    }
    if (pos < s.length() && (s.at(pos) == QLatin1Char('+') || s.at(pos) == QLatin1Char('-'))) {
        const QString off = s.mid(pos + 1).remove(QLatin1Char(':'));
        if (off.length() >= 4) {
            bool ok1 = false, ok2 = false;
            const int h = off.left(2).toInt(&ok1);
            const int m = off.mid(2, 2).toInt(&ok2);
            if (ok1 && ok2) {
                const int secs = (h * 60 + m) * 60;
                // local = utc + offset, so utc = local - offset
                dt = dt.addSecs(s.at(pos) == QLatin1Char('+') ? -secs : secs);
            }
        }
    }
    return dt.toLocalTime();
}

QList<TtProject> ttParseProjects(const QVariant &json)
{
    QList<TtProject> out;
    const QVariantList list = json.toList();
    for (int i = 0; i < list.size(); ++i) {
        const QVariantMap m = list.at(i).toMap();
        TtProject p;
        p.id = m.value("id").toString();
        p.name = m.value("name").toString();
        p.isNote = m.value("kind").toString().compare("NOTE", Qt::CaseInsensitive) == 0;
        p.closed = m.value("closed").toBool();
        if (!p.id.isEmpty())
            out << p;
    }
    return out;
}

TtTask ttParseTask(const QVariantMap &m)
{
    TtTask t;
    t.id = m.value("id").toString();
    t.projectId = m.value("projectId").toString();
    t.title = m.value("title").toString();
    QStringList parts;
    const QString content = m.value("content").toString();
    const QString desc = m.value("desc").toString();
    if (!content.isEmpty())
        parts << content;
    if (!desc.isEmpty() && desc != content)
        parts << desc;
    const QVariantList items = m.value("items").toList();
    for (int j = 0; j < items.size(); ++j) {
        const QVariantMap it = items.at(j).toMap();
        const bool done = it.value("status").toInt() != 0;
        parts << QString::fromUtf8(done ? "\xE2\x98\x91 " : "\xE2\x98\x90 ") + it.value("title").toString();
    }
    t.text = parts.join("\n");
    t.due = ttParseDate(m.value("dueDate").toString());
    t.completed = m.value("status").toInt() == 2;
    t.kind = m.value("kind").toString().toUpper();
    t.isNote = t.kind == QLatin1String("NOTE");
    t.timeZone = m.value("timeZone").toString();
    t.hasItems = !items.isEmpty();
    t.textEditable = items.isEmpty() && desc.isEmpty() && t.kind != QLatin1String("CHECKLIST");
    t.repeating = !m.value("repeatFlag").toString().isEmpty();
    const QVariantList tags = m.value("tags").toList();
    for (int j = 0; j < tags.size(); ++j) {
        const QString tag = tags.at(j).toString().simplified().replace(QLatin1Char(' '), QLatin1Char('_'));
        if (!tag.isEmpty()) {
            t.tags << tag;
            t.rawTags << tags.at(j).toString();
        }
    }
    return t;
}

QList<TtTask> ttParseProjectData(const QVariant &json)
{
    QList<TtTask> out;
    const QVariantList tasks = json.toMap().value("tasks").toList();
    for (int i = 0; i < tasks.size(); ++i) {
        const TtTask t = ttParseTask(tasks.at(i).toMap());
        if (!t.id.isEmpty())
            out << t;
    }
    return out;
}

QString ttFingerprint(const TtTask &t)
{
    QStringList tags = t.tags;
    tags.sort();
    QStringList f;
    f << t.title << t.text << ttFormatDate(t.due) << (t.completed ? "1" : "0")
      << (t.isNote ? "1" : "0") << tags.join(" ");
    const QByteArray data = f.join(QString(QChar(0x1f))).toUtf8();
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex());
}

QString ttFormatDate(const QDateTime &dt)
{
    return dt.isValid() ? dt.toUTC().toString("yyyy-MM-ddTHH:mm:ss") + "+0000" : QString();
}

static QByteArray jsonString(const QString &s)
{
    QString out = "\"";
    for (int i = 0; i < s.size(); ++i) {
        const ushort c = s.at(i).unicode();
        if (c == '"' || c == '\\')
            out += QString("\\") + s.at(i);
        else if (c == '\n')
            out += "\\n";
        else if (c < 0x20)
            out += "\\u" + QString::number(c, 16).rightJustified(4, QLatin1Char('0'));
        else
            out += s.at(i);
    }
    return (out + "\"").toUtf8();
}

QByteArray ttToJson(const QVariant &v)
{
    if (!v.isValid())
        return "null";
    switch (int(v.type())) {
    case QVariant::Bool:
        return v.toBool() ? "true" : "false";
    case QVariant::Int:
    case QVariant::LongLong:
        return QByteArray::number(v.toLongLong());
    case QVariant::UInt:
    case QVariant::ULongLong:
        return QByteArray::number(v.toULongLong());
    case QVariant::Double: {
        const double d = v.toDouble();
        if (d > -9e15 && d < 9e15 && double(qlonglong(d)) == d)
            return QByteArray::number(qlonglong(d));
        return QByteArray::number(d, 'g', 17);
    }
    case QVariant::StringList:
    case QVariant::List: {
        const QVariantList l = v.toList();
        QByteArray out = "[";
        for (int i = 0; i < l.size(); ++i)
            out += (i ? "," : "") + ttToJson(l.at(i));
        return out + "]";
    }
    case QVariant::Map: {
        const QVariantMap m = v.toMap();
        QByteArray out = "{";
        for (QVariantMap::const_iterator it = m.constBegin(); it != m.constEnd(); ++it)
            out += (it == m.constBegin() ? "" : ",") + jsonString(it.key()) + ":" + ttToJson(it.value());
        return out + "}";
    }
    default:
        return jsonString(v.toString());
    }
}

void ttSplitTags(const QString &text, QString *body, QStringList *tags)
{
    *body = text;
    tags->clear();
    int end = text.size();
    while (end > 0 && text.at(end - 1).isSpace())
        --end;
    const int start = end > 0 ? text.lastIndexOf(QLatin1Char('\n'), end - 1) + 1 : 0;
    const QStringList words = text.mid(start, end - start).simplified().split(' ', QString::SkipEmptyParts);
    for (int i = 0; i < words.size(); ++i)
        if (words.at(i).size() < 2 || words.at(i).at(0) != QLatin1Char('#') || words.at(i).at(1) == QLatin1Char('#'))
            return;
    for (int i = 0; i < words.size(); ++i)
        if (!tags->contains(words.at(i).mid(1)))
            *tags << words.at(i).mid(1);
    if (tags->isEmpty())
        return;
    int bodyEnd = start;
    while (bodyEnd > 0 && text.at(bodyEnd - 1).isSpace())
        --bodyEnd;
    *body = text.left(bodyEnd);
}

static QString decodeEntity(const QString &name)
{
    bool ok = false;
    uint code = 0;
    if (name.startsWith("#x", Qt::CaseInsensitive))
        code = name.mid(2).toUInt(&ok, 16);
    else if (name.startsWith('#'))
        code = name.mid(1).toUInt(&ok);
    if (ok && code)
        return QString::fromUcs4(&code, 1);
    if (name == "amp") return "&";
    if (name == "lt") return "<";
    if (name == "gt") return ">";
    if (name == "quot") return "\"";
    if (name == "apos") return "'";
    if (name == "nbsp") return " ";
    return QString();
}

static bool isBlockTag(const QString &tag)
{
    return tag == "div" || tag == "p" || tag == "li" || tag == "ul" || tag == "ol" || tag == "tr"
        || tag == "table" || tag == "blockquote" || (tag.size() == 2 && tag.at(0) == 'h' && tag.at(1).isDigit());
}

QString ttHtmlToText(const QString &html)
{
    // Without any line markup the line breaks in the source are the real ones.
    const bool markup = html.contains(QRegExp("<(br|div|p|li|tr|h[1-6])[\\s/>]", Qt::CaseInsensitive));
    QString out;
    int i = 0;
    while (i < html.size()) {
        const QChar ch = html.at(i);
        if (ch == '<') {
            if (html.mid(i, 4) == "<!--") {
                const int end = html.indexOf("-->", i + 4);
                i = end < 0 ? html.size() : end + 3;
                continue;
            }
            int end = html.indexOf('>', i);
            if (end < 0)
                break;
            const QString inside = html.mid(i + 1, end - i - 1).toLower();
            i = end + 1;
            const bool closing = inside.startsWith('/');
            const QString tag = inside.mid(closing ? 1 : 0).section(QRegExp("[\\s/]"), 0, 0);
            if (!closing && !inside.endsWith('/') && (tag == "head" || tag == "style" || tag == "script" || tag == "title")) {
                // An unclosed head must not swallow the text: go on right after the tag.
                const int close = html.indexOf("</" + tag, i, Qt::CaseInsensitive);
                end = close < 0 ? -1 : html.indexOf('>', close);
                if (end >= 0)
                    i = end + 1;
            } else if (tag == "br") {
                out += '\n';
            } else if (isBlockTag(tag)) {
                if (!out.isEmpty() && !out.endsWith('\n'))
                    out += '\n';
            } else if (tag == "input" && inside.contains("checkbox")) {
                out += QString::fromUtf8(inside.contains(QRegExp("\\schecked")) ? "\xE2\x98\x91 " : "\xE2\x98\x90 ");
            }
            continue;
        }
        if (ch == '&') {
            const int end = html.indexOf(';', i);
            const QString text = end > i && end - i <= 10 ? decodeEntity(html.mid(i + 1, end - i - 1)) : QString();
            if (!text.isEmpty()) {
                out += text;
                i = end + 1;
                continue;
            }
        }
        if (markup && (ch == '\n' || ch == '\r' || ch == '\t' || ch == ' ')) {
            if (!out.isEmpty() && !out.at(out.size() - 1).isSpace())
                out += ' ';
        } else {
            out += ch;
        }
        ++i;
    }
    // Spaces before a line break come from the source layout.
    out.replace(QRegExp("[ \\t]+\\n"), "\n");
    return out.trimmed();
}

QString ttHtmlSkeleton(const QString &html)
{
    QString s = html, out;
    QRegExp style("<style.*</style>", Qt::CaseInsensitive);
    style.setMinimal(true);
    s.remove(style);
    bool inTag = false;
    for (int i = 0; i < s.size(); ++i) {
        const QChar ch = s.at(i);
        if (ch == '<')
            inTag = true;
        out += !inTag && ch.isLetterOrNumber() ? QChar('x') : ch;
        if (ch == '>')
            inTag = false;
    }
    // Attribute values can hold text too.
    out.replace(QRegExp("(value|title|alt|href|src|content)\\s*=\\s*(\"[^\"]*\"|'[^']*')", Qt::CaseInsensitive), "\\1=x");
    return out.simplified();
}
