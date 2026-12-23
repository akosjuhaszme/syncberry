// SPDX-License-Identifier: MIT
#include "TickTickParse.h"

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

TtTask ttParseTask(const QVariant &json)
{
    const QVariantMap m = json.toMap();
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
    t.hasTagsField = m.contains("tags");
    const QVariantList tags = m.value("tags").toList();
    for (int j = 0; j < tags.size(); ++j) {
        const QString tag = tags.at(j).toString().simplified().replace(QLatin1Char(' '), QLatin1Char('_'));
        if (!tag.isEmpty())
            t.tags << tag;
    }
    return t;
}

QList<TtTask> ttParseProjectData(const QVariant &json)
{
    QList<TtTask> out;
    const QVariantList tasks = json.toMap().value("tasks").toList();
    for (int i = 0; i < tasks.size(); ++i) {
        const TtTask t = ttParseTask(tasks.at(i));
        if (!t.id.isEmpty())
            out << t;
    }
    return out;
}
