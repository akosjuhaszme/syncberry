// SPDX-License-Identifier: MIT
#include "IcloudParse.h"
#include "IcloudCrypto.h"

#include <QRegExp>
#include <QStringList>
#include <QVariantList>

static const size_t kMaxDocument = 4 * 1024 * 1024;

namespace {

// Reads the fields of one protobuf message.
struct Proto {
    const unsigned char *p, *end;
    int field, type;
    quint64 number;            // for type 0
    const unsigned char *data; // for type 2
    size_t size;
    bool ok;

    Proto(const unsigned char *from, size_t length)
        : p(from), end(from + length), field(0), type(0), number(0), data(0), size(0), ok(true) {}

    bool varint(quint64 *out)
    {
        *out = 0;
        for (int shift = 0; shift < 64 && p < end; shift += 7) {
            const unsigned char c = *p++;
            *out |= quint64(c & 0x7f) << shift;
            if (!(c & 0x80))
                return true;
        }
        return false;
    }
    // False at the end or, with ok unset, at damaged data.
    bool next()
    {
        if (!ok || p >= end)
            return false;
        quint64 key = 0;
        ok = varint(&key);
        field = int(key >> 3);
        type = int(key & 7);
        size = 0;
        if (ok && type == 0) {
            ok = varint(&number);
        } else if (ok && type == 2) {
            quint64 length = 0;
            ok = varint(&length) && length <= quint64(end - p);
            if (ok) {
                data = p;
                size = size_t(length);
                p += size;
            }
        } else if (ok && (type == 1 || type == 5)) {
            const int skip = type == 1 ? 8 : 4;
            ok = end - p >= skip;
            if (ok)
                p += skip;
        } else {
            ok = false;
        }
        return ok && field > 0;
    }
};

bool find(const unsigned char **data, size_t *size, int field)
{
    Proto m(*data, *size);
    while (m.next()) {
        if (m.field == field && m.type == 2) {
            *data = m.data;
            *size = m.size;
            return true;
        }
    }
    return false;
}

struct Style {
    int kind;   // -1 for ordinary text
    int indent;
    bool done;
    Style() : kind(-1), indent(0), done(false) {}
};

Style paragraphStyle(const unsigned char *data, size_t size)
{
    Style s;
    Proto m(data, size);
    while (m.next()) {
        if (m.field == 1 && m.type == 0)
            s.kind = int(m.number);
        else if (m.field == 4 && m.type == 0)
            s.indent = int(qMin(m.number, quint64(8)));
        else if (m.field == 5 && m.type == 2) {
            Proto todo(m.data, m.size);
            while (todo.next())
                if (todo.field == 2 && todo.type == 0)
                    s.done = todo.number != 0;
        }
    }
    return s;
}

QString withMarks(const QString &text, const unsigned char *doc, size_t docSize)
{
    QList<QPair<int, Style> > runs; // end of the run, its style
    int at = 0;
    Proto m(doc, docSize);
    while (m.next()) {
        if (m.field != 5 || m.type != 2)
            continue;
        Style style;
        Proto run(m.data, m.size);
        while (run.next()) {
            if (run.field == 1 && run.type == 0)
                at += int(qMin(run.number, quint64(text.size())));
            else if (run.field == 2 && run.type == 2)
                style = paragraphStyle(run.data, run.size);
        }
        runs << qMakePair(at, style);
    }
    QString out;
    int r = 0, number = 0;
    for (int start = 0; start <= text.size(); ) {
        int stop = text.indexOf(QLatin1Char('\n'), start);
        if (stop < 0)
            stop = text.size();
        while (r < runs.size() && runs.at(r).first <= start)
            ++r;
        const Style s = r < runs.size() ? runs.at(r).second : Style();
        number = s.kind == 102 ? number + 1 : 0;
        if (s.kind >= 100 && s.kind <= 103) {
            out += QString(2 * s.indent, QLatin1Char(' '));
            out += s.kind == 103 ? QString::fromUtf8(s.done ? "\xE2\x98\x91 " : "\xE2\x98\x90 ")
                 : s.kind == 102 ? QString::number(number) + ". "
                 : s.kind == 101 ? QString("- ") : QString::fromUtf8("\xE2\x80\xA2 ");
        }
        out += text.mid(start, stop - start);
        if (stop < text.size())
            out += QLatin1Char('\n');
        start = stop + 1;
    }
    return out;
}

} // namespace

bool icDocumentText(const QByteArray &base64, bool marks, QString *text)
{
    const QByteArray packed = QByteArray::fromBase64(base64);
    std::string doc;
    if (packed.isEmpty() || !inflateBytes(std::string(packed.constData(), packed.size()), kMaxDocument, &doc))
        return false;
    // Reminders: Document.version[0].data; Notes: NoteStoreProto.document.note.
    const unsigned char *data = reinterpret_cast<const unsigned char *>(doc.data());
    size_t size = doc.size();
    if (!find(&data, &size, 2) || !find(&data, &size, 3))
        return false;
    const unsigned char *body = data;
    size_t bodySize = size;
    if (!find(&body, &bodySize, 2)) { // no text at all
        text->clear();
        return true;
    }
    *text = QString::fromUtf8(reinterpret_cast<const char *>(body), int(bodySize));
    text->replace(QChar(0x2028), QLatin1Char('\n')); // a line break inside a paragraph, one character too
    if (marks)
        *text = withMarks(*text, data, size);
    text->replace(QChar(0xFFFC), QLatin1String("[attachment]"));
    return true;
}

QVariant icField(const QVariantMap &record, const char *name)
{
    return record.value("fields").toMap().value(name).toMap().value("value");
}

QString icReference(const QVariantMap &record, const char *name)
{
    QVariant v = icField(record, name);
    if (v.type() == QVariant::List)
        v = v.toList().isEmpty() ? QVariant() : v.toList().first();
    return v.toMap().value("recordName").toString();
}

QString icText(const QVariantMap &record, const char *name)
{
    const QVariantMap f = record.value("fields").toMap().value(name).toMap();
    if (f.value("type").toString() == "ENCRYPTED_BYTES")
        return QString::fromUtf8(QByteArray::fromBase64(f.value("value").toString().toLatin1()));
    return f.value("value").toString();
}

static QString number(const QVariant &v)
{
    return QString::number(v.toDouble(), 'f', 0);
}

static QString document(const QVariantMap &record, const char *name, IcItem *item)
{
    const QByteArray data = icField(record, name).toString().toLatin1();
    QString text;
    if (!data.isEmpty() && !icDocumentText(data, false, &text))
        item->readable = false;
    return text;
}

// Apple stores these lists as JSON in base64, older records as plain lists.
static QStringList numbersIn(const QVariant &field, const char *pattern)
{
    QStringList found;
    if (field.type() == QVariant::List) {
        const QVariantList list = field.toList();
        for (int i = 0; i < list.size(); ++i)
            found << QString::number(list.at(i).toInt());
        return found;
    }
    const QString json = QString::fromUtf8(QByteArray::fromBase64(field.toString().toLatin1()));
    QRegExp rx(pattern);
    for (int at = 0; (at = rx.indexIn(json, at)) >= 0; at += rx.matchedLength())
        found << rx.cap(1);
    return found;
}

QString icRepeats(const QVariantMap &rule)
{
    static const char *const units[] = { "day", "week", "month", "year", "hour" };
    static const char *const names[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    bool ok = false;
    const int unit = icField(rule, "Frequency").toInt(&ok);
    if (!ok || unit < 0 || unit > 4)
        return "Repeats";
    const int interval = icField(rule, "Interval").toInt();
    QString text = QString("Repeats every ") + (interval > 1 ? QString("%1 %2s").arg(interval).arg(units[unit]) : QString(units[unit]));
    const QVariant week = icField(rule, "DaysOfTheWeek");
    // "The first Monday" is left out, so that it does not read as every Monday.
    if (numbersIn(week, "\"weekNumber\"\\s*:\\s*(-?[1-9])").isEmpty() || week.type() == QVariant::List) {
        const QStringList days = numbersIn(week, "\"dayOfTheWeek\"\\s*:\\s*([1-7])");
        QStringList shown;
        for (int i = 0; i < days.size(); ++i)
            if (days.at(i).toInt() >= 1 && days.at(i).toInt() <= 7)
                shown << names[days.at(i).toInt() - 1];
        if (!shown.isEmpty())
            text += " on " + shown.join(", ");
    }
    const QStringList dates = numbersIn(icField(rule, "DaysOfTheMonth"), "([1-9][0-9]?)(?![0-9])");
    if (unit == 2 && !dates.isEmpty() && !QByteArray::fromBase64(icField(rule, "DaysOfTheMonth").toString().toLatin1()).contains('-'))
        text += " on day " + dates.join(", ");
    return text;
}

IcItem icParseReminder(const QVariantMap &record)
{
    IcItem r;
    r.record = record.value("recordName").toString();
    r.list = icReference(record, "List");
    r.gone = icField(record, "Deleted").toInt() != 0;
    r.completed = icField(record, "Completed").toInt() != 0;
    r.title = document(record, "TitleDocument", &r).simplified();
    r.text = document(record, "NotesDocument", &r);
    if (r.title.isEmpty())
        r.title = r.readable ? "(no title)" : "(could not be read)";
    if (!icField(record, "RecurrenceRuleIDs").toList().isEmpty())
        r.repeats = "Repeats"; // the rule itself is a record of its own
    const QVariant due = icField(record, "DueDate");
    if (due.isValid() && !due.isNull()) {
        const QDateTime utc = QDateTime::fromMSecsSinceEpoch(qint64(due.toDouble())).toUTC();
        // Without a time zone the clock time counts, wherever the phone is.
        const bool floating = icField(record, "AllDay").toInt() != 0 || icField(record, "TimeZone").toString().isEmpty();
        r.due = floating ? QDateTime(utc.date(), utc.time(), Qt::LocalTime) : utc.toLocalTime();
    }
    r.stamp = record.value("recordChangeTag").toString();
    return r;
}

IcItem icParseNote(const QVariantMap &record)
{
    IcItem n;
    n.isNote = true;
    n.record = record.value("recordName").toString();
    n.title = icText(record, "TitleEncrypted").simplified();
    QString folder = icReference(record, "Folder");
    if (folder.isEmpty())
        folder = icReference(record, "Folders");
    n.gone = icField(record, "Deleted").toInt() != 0 || record.value("deleted").toBool()
        || folder.section('/', -1).startsWith("TrashFolder")
        || record.value("recordType").toString() == "PasswordProtectedNote";
    n.stamp = number(icField(record, "ModificationDate"));
    const QByteArray data = icField(record, "TextDataEncrypted").toString().toLatin1();
    if (data.isEmpty() || !icDocumentText(data, true, &n.text)) {
        n.readable = false;
        return n;
    }
    // The first line of a note is its title.
    const QString first = n.text.section('\n', 0, 0);
    if (n.title.isEmpty())
        n.title = first.simplified();
    if (first.simplified() == n.title)
        n.text = n.text.section('\n', 1);
    return n;
}
