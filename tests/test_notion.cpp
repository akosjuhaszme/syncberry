// SPDX-License-Identifier: MIT
#include "NotionEdit.h"
#include "NotionParse.h"
#include "check.h"

static QString u8(const char *s) { return QString::fromUtf8(s); }

// Makes the replacements like Notion does; each old text has to occur exactly once.
static QString merged(const QString &markdown, const QString &phone, QString *problem)
{
    QList<NotionReplacement> list;
    *problem = notionMerge(markdown, phone, &list);
    QString now = markdown;
    for (int i = 0; i < list.size(); ++i) {
        CHECK(now.count(list.at(i).first) == 1);
        now.replace(list.at(i).first, list.at(i).second);
    }
    return now;
}

int main()
{
    const QString page = u8("# Shopping\n- [ ] milk\n- [x] **fresh** bread\nSee [the list](https://a.example/x)\n"
                            "<table><tr><td>a</td><td>b</td></tr></table>");
    const QString text = u8("Shopping\n\xE2\x98\x90 milk\n\xE2\x98\x91 fresh bread\n"
                            "See the list (https://a.example/x)\na | b");
    CHECK(notionMarkdownToText(page) == text);

    // Ticking a box and changing a word leaves all other formatting alone.
    QString problem, phone = text;
    phone.replace(u8("\xE2\x98\x90 milk"), u8("\xE2\x98\x91 milk")).replace("fresh bread", "fresh rolls");
    QString now = merged(page, phone, &problem);
    CHECK(problem.isEmpty());
    CHECK(now == QString(page).replace("[ ] milk", "[x] milk").replace("bread", "rolls"));

    // New and deleted lines.
    now = merged(page, QString(text).replace("milk\n", u8("milk\n\xE2\x98\x90 2 * eggs\n")), &problem);
    CHECK(problem.isEmpty() && now.contains("- [ ] milk\n- [ ] 2 \\* eggs\n"));
    now = merged(page, QString(text).remove(u8("\xE2\x98\x90 milk\n")), &problem);
    CHECK(problem.isEmpty() && now == QString(page).remove("- [ ] milk\n"));

    // What cannot be expressed is refused, not guessed.
    CHECK(merged(page, QString(text).replace("a | b", "a | c"), &problem) == page && !problem.isEmpty());
    CHECK(merged(page, "only this", &problem) == page && !problem.isEmpty());
    CHECK(merged(page, text, &problem) == page && problem.isEmpty());
    // Two equal lines: the right one changes.
    now = merged("same\nmiddle\nsame", "same\nmiddle\nother", &problem);
    CHECK(problem.isEmpty() && now == "same\nmiddle\nother");

    CHECK(notionSameText("- a\n\n b  c", u8("\xE2\x80\xA2 a\nb c")));
    CHECK(notionMarkdownToText(notionFromText("1 * 2\n- [x]")) == u8("1 * 2\n\xE2\x80\xA2 [x]"));

    // The line that names Notion is not part of the page.
    CHECK(notionPageText(notionNoteText("body")).trimmed() == "body");
    CHECK(notionHash("t", notionNoteText("body")) == notionHash("t", "body"));
    return result("notion");
}
