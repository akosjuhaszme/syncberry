// SPDX-License-Identifier: MIT
#include "NotionFetch.h"
#include "NotionEdit.h"
#include "TickTickParse.h"
#include "TlsHttp.h"
#include "Version.h"

#include <QElapsedTimer>
#include <QVariantList>
#include <bb/data/JsonDataAccess>
#include <unistd.h>

static const char *kHost = "api.notion.com";
static const char *kVersion = "2026-03-11";
static const int kPause = 350;          // ms between requests: Notion allows 180 a minute
static const int kTimeout = 30000;      // ms
static const int kMaxWait = 20;         // seconds
static const int kMaxLists = 20;        // of 50 pages each
static const int kMaxText = 20000;      // characters of one note

struct Client {
    std::vector<std::string> headers;
    std::string caFile;
    int budgetMs;
    QElapsedTimer clock;
    QString tlsInfo;

    bool timeLeft() const { return clock.elapsed() < budgetMs; }
    int request(const char *method, const QByteArray &path, const QByteArray &json, QVariantMap *reply, QString *error);
};

static const char *kPages = "/v1/pages"; // a POST there makes a page, any other one is a search

// Only what reads is repeated after a server error.
int Client::request(const char *method, const QByteArray &path, const QByteArray &json, QVariantMap *reply, QString *error)
{
    TlsHttpResult r;
    const bool creates = !qstrcmp(method, "POST") && path == kPages;
    const bool reads = qstrcmp(method, "PATCH") != 0 && !creates;
    for (int attempt = 0; ; ++attempt) {
        usleep(kPause * 1000);
        r = tlsHttpRequest(method, kHost, path.constData(), headers, std::string(json.constData(), json.size()), caFile, kTimeout);
        const bool temporary = r.error.empty() && (r.status == 429 || (reads && r.status >= 500 && r.status <= 599));
        const int wait = r.retryAfter > 0 ? r.retryAfter : 2;
        if (!temporary || attempt == 1 || wait > kMaxWait || clock.elapsed() + wait * 1000 >= budgetMs)
            break;
        sleep(wait);
    }
    if (tlsInfo.isEmpty())
        tlsInfo = QString::fromUtf8(r.tlsInfo.c_str());
    if (!r.error.empty()) {
        *error = QString::fromUtf8(r.error.c_str());
        return 0;
    }
    bb::data::JsonDataAccess access;
    *reply = access.loadFromBuffer(QByteArray(r.body.data(), int(r.body.size()))).toMap();
    const bool valid = !access.hasError();
    if (r.status == 401)
        *error = "the token is invalid or has expired";
    else if (r.status == 403)
        *error = QString("the connection needs the \"%1 content\" capability").arg(creates ? "Insert" : reads ? "Read" : "Update");
    else if (r.status != 200)
        *error = QString("HTTP %1 %2").arg(r.status).arg(reply->value("message").toString().left(200));
    else if (!valid)
        *error = "invalid JSON";
    return r.status == 200 && !valid ? 0 : r.status;
}

// Page ids go into paths, so only what an id can consist of is let through.
static bool isId(const QString &id)
{
    for (int i = 0; i < id.size(); ++i)
        if (!id.at(i).isLetterOrNumber() && id.at(i) != QLatin1Char('-'))
            return false;
    return !id.isEmpty();
}

static QByteArray pagePath(const QString &id)
{
    return "/v1/pages/" + id.toLatin1();
}

// Returns the HTTP status; *truncated also if the text is too long for a note.
static int readText(Client *http, const QString &id, QString *markdown, QString *text, bool *truncated, QString *error)
{
    QVariantMap reply;
    const int status = http->request("GET", pagePath(id) + "/markdown?markdown_version=v1", QByteArray(), &reply, error);
    if (status == 200 && !reply.contains("markdown")) {
        *error = "no text in the answer";
        return -1;
    }
    *markdown = reply.value("markdown").toString();
    *truncated = reply.value("truncated").toBool() || markdown->size() > 4 * kMaxText;
    *text = notionMarkdownToText(markdown->left(4 * kMaxText));
    *truncated = *truncated || text->size() > kMaxText;
    return status;
}

// False if the page has to be handled as one that changed in Notion.
static bool sendEdit(Client *http, const NotionEdit &edit, NotionSent *sent)
{
    sent->id = edit.id;
    sent->title = edit.title;
    sent->hash = edit.hash;
    sent->keepTrying = true;
    QVariantMap reply;
    int status = http->request("GET", pagePath(edit.id), QByteArray(), &reply, &sent->problem);
    if (status == 404)
        return false;
    if (status != 200)
        return true;
    const NotionPage page = notionParsePage(reply);
    if (page.id.isEmpty() || page.trashed)
        return false;
    QString markdown, text;
    bool truncated = false;
    if (readText(http, edit.id, &markdown, &text, &truncated, &sent->problem) != 200)
        return true;
    const QString title = edit.title.simplified();
    // Also true if an earlier sync sent the edit but the answer got lost.
    if (title == page.title && notionSameText(text, edit.text))
        return true;
    if (notionHash(page.title, notionNoteText(text)) != edit.baseHash
            && notionOldHash(page.title, notionOldNoteText(text)) != edit.baseHash
            && (edit.baseEdited.isEmpty() || edit.baseEdited != page.edited))
        return false;

    sent->keepTrying = false;
    if (truncated) {
        sent->problem = "the page is too long";
        return true;
    }
    if (title.isEmpty()) {
        sent->problem = "the title is empty";
        return true;
    }
    QVariantMap change;
    if (QString(markdown).remove("<empty-block/>").trimmed().isEmpty()) {
        QVariantMap content;
        content.insert("new_str", notionFromText(edit.text));
        change.insert("type", "replace_content");
        change.insert("replace_content", content);
    } else {
        QList<NotionReplacement> replacements;
        sent->problem = notionMerge(markdown, edit.text, &replacements);
        if (!sent->problem.isEmpty())
            return true;
        QVariantList updates;
        for (int i = 0; i < replacements.size(); ++i) {
            QVariantMap update;
            update.insert("old_str", replacements.at(i).first);
            update.insert("new_str", replacements.at(i).second);
            updates << update;
        }
        QVariantMap content;
        content.insert("content_updates", updates);
        change.insert("type", "update_content");
        change.insert("update_content", content);
    }
    if (!http->timeLeft()) {
        sent->problem = "no time left";
        sent->keepTrying = true;
        return true;
    }
    if (!notionSameText(text, edit.text)) {
        status = http->request("PATCH", pagePath(edit.id) + "/markdown", ttToJson(change), &reply, &sent->problem);
        if (status != 200) {
            sent->keepTrying = status != 400;
            return true;
        }
        if (!notionSameText(notionMarkdownToText(reply.value("markdown").toString()), edit.text)) {
            sent->problem = "Notion took over only a part of it";
            sent->keepTrying = true;
            return true;
        }
        sent->wrote = true;
    }
    if (title != page.title) {
        QVariantMap content, part, property, properties, body;
        content.insert("content", title);
        part.insert("text", content);
        property.insert("title", QVariantList() << part);
        properties.insert("title", property); // the id of the title property is always "title"
        body.insert("properties", properties);
        status = http->request("PATCH", pagePath(edit.id), ttToJson(body), &reply, &sent->problem);
        if (status != 200) {
            sent->keepTrying = status != 400;
            return true;
        }
        sent->wrote = true;
    }
    return true;
}

// Follows a page up to the top. *way: the ids of the pages and databases on it, the page first.
// False if Notion gave no answer about one of them.
class Tree
{
public:
    Tree(Client *http, const QMap<QString, NotionPage> &pages, const QMap<QString, QString> &old, QMap<QString, QString> *nodes)
        : m_http(http), m_pages(pages), m_old(old), m_nodes(nodes), m_asked(0) {}

    bool follow(const NotionPage &page, QStringList *way, QString *title)
    {
        *way = QStringList(page.id);
        *title = page.title;
        QString ref = page.parent;
        for (int depth = 0; depth < 40 && !ref.isEmpty(); ++depth) {
            const QString id = ref.mid(2);
            QString next, name;
            if (ref.startsWith("p:") && m_pages.contains(id)) {
                next = m_pages.value(id).parent;
                name = m_pages.value(id).title;
            } else {
                if (!known(ref))
                    return false;
                const QString node = m_nodes->value(ref);
                if (node == "-") // not shared, so what is below it is the top
                    return true;
                next = node.section('|', 0, 0);
                name = node.section('|', 1);
            }
            if (ref.startsWith("p:") || ref.startsWith("d:")) {
                *way << id;
                *title = name;
            }
            ref = next;
        }
        return true;
    }

private:
    bool known(const QString &ref)
    {
        if (m_nodes->contains(ref))
            return true;
        if (m_old.contains(ref)) {
            m_nodes->insert(ref, m_old.value(ref));
            return true;
        }
        if (m_failed.contains(ref) || !isId(ref.mid(2)) || !m_http->timeLeft() || m_asked >= kMaxAsked)
            return false;
        ++m_asked;
        const char *path = ref.startsWith("d:") ? "/v1/databases/" : ref.startsWith("s:") ? "/v1/data_sources/"
                         : ref.startsWith("b:") ? "/v1/blocks/" : "/v1/pages/";
        QVariantMap reply;
        QString error, title;
        const int status = m_http->request("GET", path + ref.mid(2).toLatin1(), QByteArray(), &reply, &error);
        if (status == 200) {
            const QVariantList parts = reply.value("title").toList();
            for (int i = 0; i < parts.size(); ++i)
                title += parts.at(i).toMap().value("plain_text").toString();
            if (ref.startsWith("p:"))
                title = notionParsePage(reply).title;
            title = title.simplified();
            m_nodes->insert(ref, notionParent(reply) + "|" + (title.isEmpty() ? QString("Untitled") : title));
        } else if (status == 400 || status == 403 || status == 404) {
            m_nodes->insert(ref, "-");
        } else {
            m_failed.insert(ref);
            return false;
        }
        return true;
    }

    static const int kMaxAsked = 60; // Notion allows three requests a second
    Client *m_http;
    const QMap<QString, NotionPage> &m_pages;
    QMap<QString, QString> m_old, *m_nodes;
    QSet<QString> m_failed;
    int m_asked;
};

static NewNoteResult notSent(const NewNote &note, const char *why)
{
    NewNoteResult out;
    out.note = note;
    out.unclear = note.tried.isValid(); // as it was before
    out.problem = why;
    return out;
}

// Makes the page for a new note. parent: empty for the top level of the private section,
// which only a personal access token may do.
// pages: the ones Notion just listed.
static NewNoteResult createPage(Client *http, const NewNote &note, const QString &parent, const QList<NotionPage> &pages)
{
    NewNoteResult out;
    out.note = note;
    // The answer to an earlier attempt got lost: Notion may have the page.
    for (int i = 0; i < pages.size() && note.tried.isValid(); ++i) {
        const QDateTime made = ttParseDate(pages.at(i).created);
        if (pages.at(i).title == note.title && made.isValid() && note.tried.secsTo(made) > -120) {
            out.remote = pages.at(i).id;
            return out;
        }
    }
    QVariantMap under, content, part, property, properties, body, reply;
    if (parent.isEmpty()) {
        under.insert("type", "workspace");
        under.insert("workspace", true);
    } else {
        under.insert("type", "page_id");
        under.insert("page_id", parent);
    }
    content.insert("content", note.title);
    part.insert("text", content);
    property.insert("title", QVariantList() << part);
    properties.insert("title", property);
    body.insert("parent", under);
    body.insert("properties", properties);
    if (!note.text.isEmpty())
        body.insert("markdown", notionFromText(note.text));
    const int status = http->request("POST", kPages, ttToJson(body), &reply, &out.problem);
    if (status == 200) {
        out.remote = reply.value("id").toString();
        if (isId(out.remote))
            return out;
        out.remote.clear();
        out.problem = "Notion's answer names no page";
    }
    if (status == 404)
        out.problem = "the page chosen for new notes is not shared with the connection";
    out.status = status;
    out.unclear = status == 0 || status == 200 || status >= 500;
    out.keepTrying = status != 400;
    return out;
}

NotionResult notionFetch(const NotionJob &job)
{
    NotionResult result;
    Client http;
    http.headers.push_back("Authorization: Bearer " + std::string(job.token.constData(), job.token.size()));
    http.headers.push_back(std::string("Notion-Version: ") + kVersion);
    http.headers.push_back("Accept: application/json");
    http.headers.push_back("User-Agent: SyncBerry/" SYNCBERRY_VERSION " (BlackBerry 10)");
    http.caFile = job.caFile.constData();
    http.budgetMs = job.budgetMs;
    http.clock.start();

    QSet<QString> settled; // pages whose text must not be read back in this sync
    for (int i = 0; i < job.edits.size() && http.timeLeft(); ++i) {
        NotionSent sent;
        if (!isId(job.edits.at(i).id) || !sendEdit(&http, job.edits.at(i), &sent))
            continue;
        result.sent << sent;
        settled.insert(sent.id);
    }

    QList<NotionPage> changed;
    QList<NotionPage> unknown; // not on the phone yet
    QStringList top, others;
    QMap<QString, NotionPage> pages;
    QString onlyTop, named;
    QString cursor;
    bool complete = false;
    for (int n = 0; n < kMaxLists && !complete; ++n) {
        if (n && !http.timeLeft())
            break;
        QByteArray query = "{\"filter\":{\"property\":\"object\",\"value\":\"page\"},"
                           "\"sort\":{\"timestamp\":\"last_edited_time\",\"direction\":\"descending\"},\"page_size\":50";
        if (!cursor.isEmpty())
            query += ",\"start_cursor\":\"" + cursor.toLatin1() + "\"";
        QVariantMap reply;
        const int status = http.request("POST", "/v1/search", query + "}", &reply, &result.error);
        result.tlsInfo = http.tlsInfo;
        if (status != 200) {
            for (int i = 0; i < job.fresh.size(); ++i)
                result.created << notSent(job.fresh.at(i), "no answer from Notion");
            return result;
        }
        const QVariantList list = reply.value("results").toList();
        for (int i = 0; i < list.size(); ++i) {
            const NotionPage p = notionParsePage(list.at(i).toMap());
            if (!isId(p.id) || result.seen.contains(p.id))
                continue;
            result.seen.insert(p.id);
            if (!p.trashed)
                pages.insert(p.id, p);
            if (!p.trashed && !p.parent.startsWith("d:") && !p.parent.startsWith("s:")) {
                (p.parent.isEmpty() ? top : others) << p.id + "|" + p.title;
                if (p.title.compare("SyncBerry", Qt::CaseInsensitive) == 0)
                    named = p.id;
            }
            if (!p.trashed && !job.known.contains(p.id) && !job.skip.contains(p.id))
                unknown << p;
            if (p.trashed) {
                if (job.known.contains(p.id))
                    result.trashed << p.id;
            } else if (!job.skip.contains(p.id) && !settled.contains(p.id) && (!job.known.contains(p.id) || job.known.value(p.id) != p.edited)) {
                changed << p;
            }
        }
        cursor = reply.value("next_cursor").toString();
        if (!reply.value("has_more").toBool()) {
            complete = reply.value("request_status").toMap().value("type").toString() != QLatin1String("incomplete");
            break;
        }
        if (!isId(cursor))
            break;
    }

    if (job.listOnly || !job.choice.all()) {
        Tree tree(&http, pages, job.refresh ? QMap<QString, QString>() : job.nodes, &result.nodes);
        QSet<QString> out, roots;
        for (QMap<QString, NotionPage>::const_iterator it = pages.constBegin(); it != pages.constEnd(); ++it) {
            QStringList way;
            QString title;
            const bool certain = tree.follow(it.value(), &way, &title);
            if (certain && !roots.contains(way.last())) {
                roots.insert(way.last());
                result.roots << way.last() + "|" + title;
            }
            if (!certain) { // nothing is brought or deleted on a guess
                out.insert(it.key());
                result.undecided += !job.known.contains(it.key());
            } else if (!job.choice.allows(way)) {
                out.insert(it.key());
                if (job.known.contains(it.key()))
                    result.leftOut << it.key();
            }
        }
        for (int i = changed.size() - 1; i >= 0; --i)
            if (out.contains(changed.at(i).id))
                changed.removeAt(i);
    }
    if (job.askOwner && http.timeLeft()) {
        QVariantMap me;
        QString ignored;
        if (http.request("GET", "/v1/users/me", QByteArray(), &me, &ignored) == 200)
            result.owner = me.value("bot").toMap().value("owner").toMap().value("type").toString();
        if (result.owner.isEmpty())
            result.owner = "unknown";
    }
    result.parents = top + others;
    if (job.listOnly)
        return result;
    if (complete && top.size() == 1)
        onlyTop = top.first().section('|', 0, 0);
    QString parent = !job.parent.isEmpty() ? job.parent : named;
    bool topLevel = !isId(parent);
    for (int i = 0; i < job.fresh.size(); ++i) {
        NewNoteResult made;
        if (result.needsParent || !http.timeLeft()) {
            result.created << notSent(job.fresh.at(i), result.needsParent ? "choose the Notion page for new notes in Settings" : "no time left");
            continue;
        }
        made = createPage(&http, job.fresh.at(i), topLevel ? QString() : parent, unknown);
        if (topLevel && (made.status == 400 || made.status == 403)) { // an internal connection
            topLevel = false;
            parent = onlyTop;
            result.needsParent = !isId(parent);
            --i; // once more, now under a page
            continue;
        }
        result.created << made;
        for (int k = changed.size() - 1; k >= 0 && !made.remote.isEmpty(); --k)
            if (changed.at(k).id == made.remote)
                changed.removeAt(k);
        for (int k = unknown.size() - 1; k >= 0 && !made.remote.isEmpty(); --k)
            if (unknown.at(k).id == made.remote)
                unknown.removeAt(k);
    }

    for (int i = 0; i < changed.size(); ++i) {
        if (!http.timeLeft()) {
            result.waiting = changed.size() - i;
            break;
        }
        NotionPage p = changed.at(i);
        QString markdown, error;
        bool truncated = false;
        const int status = readText(&http, p.id, &markdown, &p.text, &truncated, &error);
        if (status != 200) {
            ++result.failed;
            result.unread << p.title + " (" + error + ")";
            if (!status) { // no connection: the other pages would fail too
                result.error = error;
                result.waiting = changed.size() - i - 1;
                return result;
            }
            continue;
        }
        if (truncated)
            p.text = p.text.left(kMaxText) + "\n\n(The rest of this page is only in Notion.)";
        result.changed << p;
    }

    // The search may leave a page out, so it alone does not prove that a page is gone.
    for (QMap<QString, QString>::const_iterator it = job.known.constBegin(); complete && it != job.known.constEnd(); ++it) {
        if (result.seen.contains(it.key()) || job.unshared.contains(it.key()) || !isId(it.key()))
            continue;
        if (!http.timeLeft())
            break;
        QVariantMap reply;
        QString error;
        const int status = http.request("GET", pagePath(it.key()), QByteArray(), &reply, &error);
        if (status == 200 && notionParsePage(reply).trashed)
            result.trashed << it.key();
        else if (status == 404)
            result.unshared << it.key();
        else if (!status)
            break;
    }
    return result;
}
