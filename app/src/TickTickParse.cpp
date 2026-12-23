// SPDX-License-Identifier: MIT
#include "TickTickParse.h"

#include <QCryptographicHash>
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

static QString shownTag(const QString &tag)
{
    return tag.simplified().replace(QLatin1Char(' '), QLatin1Char('_'));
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
    t.textEditable = items.isEmpty() && desc.isEmpty() && t.kind != QLatin1String("CHECKLIST");
    t.repeating = !m.value("repeatFlag").toString().isEmpty();
    const QVariantList tags = m.value("tags").toList();
    for (int j = 0; j < tags.size(); ++j) {
        const QString tag = shownTag(tags.at(j).toString());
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
