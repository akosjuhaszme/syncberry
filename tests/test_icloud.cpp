// SPDX-License-Identifier: MIT
// Apple's side is played by FakeApple; its answers have the shape documented by pyicloud (MIT).
#include "IcloudClient.h"
#include "IcloudCrypto.h"
#include "TickTickParse.h"
#include "check.h"

#include <bb/data/JsonDataAccess>
#include <psa/crypto.h>
#include <stdlib.h>
#include <unistd.h>
#include <zlib.h>

static std::string unhex(const char *hex)
{
    const QByteArray b = QByteArray::fromHex(hex);
    return std::string(b.constData(), b.size());
}

static QByteArray hex(const std::string &s) { return QByteArray(s.data(), int(s.size())).toHex(); }

static const char *kB2k =
    "487c73ce4ce5df9637b29204db31664f43b9541a8d16c62224cb5efd8c47967bdf2283ef278b30d5b41f0d37504ce8dbf4f5f5ad7320018792b3a6190d1cce15"
    "ba20205c80af6ec485583754ad1484aa5d9a5e7481f01ede7e9962ef5a8425cd20fa4bf299c8142c95da829e59ab7fae2facd1d0e1c4329f997f4a18b4bcf0d5"
    "3717e1d84b20d2ad43da28d83a4367eb64504d3b1e5474b8edba2a0dd8d0504495031b41a0e78533d22b7ac80961a1d9cc18f77cd2646b2863e062d62dc98f4b"
    "00ab734fbec9c62bc0f15c2b6f152e10f0756be6d15db3cf1e8058fc3ac4c8c96745385e163f5d34ce4c7e49cffaf9c1fe60f801455a1ed8b59497a463bb8425";
static const char *kB2kFo =
    "0f2cb49959b35f6d8f1e2f9777421cb3292432a48231b4ad48e929f6539082ceec8785f207a7757422e43ac1dd80a799626b3b6841da58a2440d7120656da4b3"
    "eb5ada0292d82abebe4f38bf8af0a0f6123767798f13fa3c8a030ec30ba5fa4ff5860e9d208c11c1b16afa9572df4c691fa09fc109a51941a94767f6d5fd8d64"
    "5ffd928039e545505a4c21844e155b7148b0574a267393ca24c6ddd58ecb90b4c7466b4de75fbb43c851840ab8af617ddfc9c4f6e2047f7edeb7e9094aa92cf6"
    "739d539bb520f1700ae18c8594a3aa4600d818897fc33ddd5673fb34cd53162143d57e39d4a15a19121241dff1fe8ad621fd2bf2b3973050a8f79c6744f97580";
static const char *kSalt = "0102030405060708090a0b0c0d0e0f10";

// Expected values made with the independent Python package "srp".
static void testSrp()
{
    std::string a;
    for (int i = 0; i < 8; ++i)
        a += unhex("ca978112ca1bbdcafac231b39a23dc4da786eff8147c4e72b9807785afee48bb");
    SrpProof p;
    const std::string pw = "P\xC3\xA4ssword 1";
    CHECK(srpProve("Someone@Example.com", pw, "s2k", unhex(kSalt), unhex(kB2k), 20136, a, &p));
    CHECK(hex(p.m1) == "e2e6747492a1fcf014434faed3726e1befb7f18c3740d463923eb106b4f41dda");
    CHECK(hex(p.m2) == "4450e43143949918d582c6b85cc6449e0d4920ce45a5bebb3dd857981f09626c");
    CHECK(hex(p.key) == "65593642f1fa70eb0ba60459f5abaaf73db74495794307026a8ea7314f121205");
    CHECK(srpProve("someone@example.com", pw, "s2k_fo", unhex(kSalt), unhex(kB2kFo), 20136, a, &p));
    CHECK(hex(p.m1) == "a2f4d91fef7200232b6be10b126e10331acedf57f7ab126c4ff31fc9710d9133");
    CHECK(hex(p.m2) == "83c34044de0acff4d5acb6289bb53919f05b7c64bb038b66c409146865e73492");
    CHECK(!srpProve("x", pw, "s2k", unhex(kSalt), std::string(256, '\0'), 20136, a, &p)); // B = 0
    CHECK(!srpProve("x", pw, "other", unhex(kSalt), unhex(kB2k), 20136, a, &p));
}

// --- Apple's documents ---

static std::string field(int number, const std::string &data)
{
    std::string s(1, char(number << 3 | 2));
    size_t n = data.size();
    for (; n > 127; n >>= 7)
        s += char(n | 128);
    return s + char(n) + data;
}

static std::string number(int f, int v) { return std::string(1, char(f << 3)) + char(v); }

static std::string run(int length, int style, bool done = false)
{
    std::string s = number(1, length);
    if (style >= 0)
        s += field(2, number(1, style) + (style == 103 ? field(5, field(1, "uuid") + number(2, done)) : ""));
    return field(5, s);
}

static QByteArray packed(const std::string &inner, bool gzip)
{
    const std::string doc = number(1, 0) + field(2, number(1, 0) + number(2, 0) + field(3, inner));
    z_stream z = z_stream();
    deflateInit2(&z, 9, Z_DEFLATED, gzip ? 31 : 15, 8, Z_DEFAULT_STRATEGY);
    char out[4096];
    z.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(doc.data()));
    z.avail_in = uInt(doc.size());
    z.next_out = reinterpret_cast<Bytef *>(out);
    z.avail_out = sizeof out;
    deflate(&z, Z_FINISH);
    const QByteArray result(out, int(sizeof out - z.avail_out));
    deflateEnd(&z);
    return result.toBase64();
}

static QByteArray noteBody()
{
    // "Lista\n" "tej\n" "keny\u00e9r\n" "k\u00e9p \uFFFC"
    return packed(field(2, "Lista\ntej\nkeny\xC3\xA9r\nk\xC3\xA9p \xEF\xBF\xBC") + run(6, 0) + run(4, 103, true) + run(7, 103) + run(5, -1), true);
}

static void testDocuments()
{
    QString text;
    // From pyicloud's test data.
    CHECK(icDocumentText("eJzjYBCS4GAQYJASEhJwy6woKS1KVQhKzc3MS0ktAgBBdwbW", false, &text) && text == "Fixture Reminder");
    CHECK(icDocumentText(noteBody(), true, &text));
    CHECK(text == QString::fromUtf8("Lista\n\xE2\x98\x91 tej\n\xE2\x98\x90 keny\xC3\xA9r\nk\xC3\xA9p [attachment]"));
    CHECK(!icDocumentText("c3ludGhldGljIG5vdGUgYm9keQ==", true, &text)); // not packed
    const QByteArray good = QByteArray::fromBase64(noteBody());
    for (int i = 0; i < good.size(); ++i) { // damaged data must neither crash nor hang
        icDocumentText(good.left(i).toBase64(), true, &text);
        QByteArray bad = good;
        bad[i] = char(bad.at(i) ^ 0x55);
        icDocumentText(bad.toBase64(), true, &text);
    }
}

// --- A small Apple ---

struct FakeApple : public IcTransport {
    bool deviceTrusted, badCookies, ended, unknownList;
    QStringList calls;
    QByteArray lastQuery;
    QByteArray created; // the last note made
    int modifyStatus;
    int slowMs;        // how long the first page of a list takes
    QString firstList; // the list asked for first
    FakeApple() : deviceTrusted(false), badCookies(false), ended(false), unknownList(false), modifyStatus(200), slowMs(0) {}

    static TlsHttpResult answer(int status, const char *headers, const QByteArray &body)
    {
        TlsHttpResult r;
        r.status = status;
        r.head = std::string("HTTP/1.1 200 X\r\n") + headers;
        r.body = std::string(body.constData(), body.size());
        return r;
    }
    static QByteArray reminder(const char *id, const char *more)
    {
        return QByteArray("{\"recordName\":\"Reminder/") + id + "\",\"recordType\":\"Reminder\",\"recordChangeTag\":\"t1\",\"fields\":{"
            "\"TitleDocument\":{\"value\":\"eJzjYBCS4GAQYJASEhJwy6woKS1KVQhKzc3MS0ktAgBBdwbW\",\"type\":\"ENCRYPTED_BYTES\"},"
            "\"List\":{\"value\":{\"recordName\":\"List/L1\"},\"type\":\"REFERENCE\"}" + more + "}}";
    }

    virtual TlsHttpResult request(const char *method, const std::string &host, const std::string &path,
                                  const std::vector<std::string> &headers, const std::string &body)
    {
        QString all;
        for (size_t i = 0; i < headers.size(); ++i)
            all += QString::fromUtf8(headers[i].c_str()) + "\n";
        const QString p = QString::fromLatin1(path.c_str()).section('?', 0, 0);
        const QByteArray b(body.data(), int(body.size()));
        calls << QString(method) + " " + p;
        CHECK(!b.contains("secret")); // the password itself never leaves

        if (host == "idmsa.apple.com") {
            const bool srp = p.contains("/signin/") || p.contains("/escrow/");
            CHECK(all.contains(srp ? "Origin: https://idmsa.apple.com\n" : "Origin: https://www.icloud.com\n"));
            CHECK(all.contains("X-Apple-Frame-Id: auth-"));
            if (p.endsWith("/signin/init"))
                return answer(200, "scnt: s1\r\nX-Apple-ID-Session-Id: id1\r\nSet-Cookie: aasp=A1; Domain=idmsa.apple.com; Path=/",
                              "{\"iteration\":1000,\"salt\":\"" + QByteArray::fromHex(kSalt).toBase64() + "\",\"protocol\":\"s2k\",\"b\":\""
                              + QByteArray::fromHex(kB2k).toBase64() + "\",\"c\":\"c-1\"}");
            CHECK(all.contains("scnt: s1\n") && all.contains("X-Apple-ID-Session-Id: id1\n") && all.contains("aasp=A1"));
            if (p.endsWith("/signin/complete")) {
                CHECK(b.contains("\"c\":\"c-1\"") && b.contains("\"m1\"") && !b.contains("\"k\""));
                const bool trusted = deviceTrusted && b.contains("trust-1");
                return trusted ? answer(200, "X-Apple-Session-Token: token-2", "{}")
                               : answer(409, "X-Apple-Session-Token: token-1", "{\"authType\":\"hsa2\"}");
            }
            if (p.endsWith("/verify/trusteddevice/securitycode") && QByteArray(method) == "PUT")
                return answer(202, "", "{}");
            if (p.endsWith("/securitycode")) {
                CHECK(p.contains("trusteddevice") || b.contains("\"phoneNumber\":{\"id\":3}"));
                return b.contains("123456") ? answer(409, "", "{\"securityCode\":{\"valid\":true}}")
                                            : answer(400, "", "{\"serviceErrors\":[{\"code\":\"-21669\",\"message\":\"x\"}]}");
            }
            if (p.endsWith("/verify/phone"))
                return answer(200, "", "{}");
            if (p.endsWith("/2sv/trust"))
                return answer(204, "X-Apple-TwoSV-Trust-Token: trust-1\r\nX-Apple-Session-Token: token-2", "");
            if (p.endsWith("/appleauth/auth"))
                return answer(200, "", "{\"phoneNumberVerification\":{\"trustedPhoneNumbers\":[{\"id\":3,\"numberWithDialCode\":\"+36 00\"}]}}");
            CHECK(!"unexpected auth request");
            return answer(404, "", "");
        }
        CHECK(!all.contains("aasp=")); // idmsa's cookie is not for others
        const char *cookie = "Set-Cookie: X-APPLE-WEBAUTH-TOKEN=\"w2\"; Domain=.icloud.com; Path=/; Secure\r\nSet-Cookie: old=; Max-Age=0";
        const QByteArray account = "{\"dsInfo\":{\"dsid\":\"77\"},\"webservices\":{\"ckdatabasews\":{\"url\":\"https://p01-ckdatabasews.icloud.com:443\"}}}";
        if (host == "setup.icloud.com") {
            if (p.endsWith("/validate")) {
                CHECK(b == "null");
                return ended ? answer(421, "", "{}") : answer(200, "", account);
            }
            CHECK(b.contains("token-2") && (deviceTrusted || b.contains("trust-1")));
            if (ended)
                return answer(421, "", "{}");
            badCookies = false;
            return answer(200, cookie, account);
        }
        if (host == "cvws.icloud-content.com") {
            CHECK(!all.contains("Cookie:"));
            return answer(200, "", QByteArray::fromBase64(noteBody()));
        }
        CHECK(host == "p01-ckdatabasews.icloud.com");
        CHECK(all.contains("X-APPLE-WEBAUTH-TOKEN=\"w2\"") && path.find("dsid=77") != std::string::npos);
        if (badCookies)
            return answer(421, "", "{}");
        if (p.contains("com.apple.reminders")) {
            if (p.endsWith("/lookup"))
                return answer(200, "", "{\"records\":[" + reminder("DONE", ",\"Completed\":{\"value\":1}") + ","
                              + reminder("DEL", ",\"Deleted\":{\"value\":1}")
                              + ",{\"recordName\":\"Reminder/MISSING\",\"serverErrorCode\":\"NOT_FOUND\"}"
                                ",{\"recordName\":\"Reminder/ODD\",\"serverErrorCode\":\"TRY_AGAIN_LATER\"}]}");
            if (b.contains("\"Lists\""))
                return answer(200, "", "{\"records\":[{\"recordName\":\"List/L1\",\"recordType\":\"List\",\"fields\":{\"Name\":{\"value\":\"Home\",\"type\":\"STRING\"}}},{\"recordName\":\"List/L3\",\"recordType\":\"List\",\"fields\":{\"Name\":{\"value\":\"Errands\",\"type\":\"STRING\"}}},"
                              "{\"recordName\":\"List/L2\",\"recordType\":\"List\",\"fields\":{\"Deleted\":{\"value\":1}}}]}");
            if (firstList.isEmpty())
                firstList = b.contains("List/L1") ? "List/L1" : "List/L3";
            usleep(slowMs * 1000);
            CHECK(b.contains("\"includeCompleted\"") && (b.contains("List/L1") || b.contains("List/L3")));
            if (!b.contains("continuationMarker"))
                return answer(200, "", "{\"continuationMarker\":\"m1\",\"records\":[" + reminder("A", ",\"DueDate\":{\"value\":1735862400000},\"TimeZone\":{\"value\":\"Europe/Budapest\"}")
                              + ",{\"recordName\":\"Alarm/1\",\"recordType\":\"Alarm\",\"fields\":{}}]}");
            return answer(200, "", "{\"records\":[" + reminder("B", ",\"AllDay\":{\"value\":1},\"DueDate\":{\"value\":1735862400000}")
                          + ",{\"recordName\":\"RecurrenceRule/1\",\"recordType\":\"RecurrenceRule\",\"fields\":{\"Frequency\":{\"value\":1},\"Interval\":{\"value\":1},"
                            "\"DaysOfTheWeek\":{\"value\":\"" + QByteArray("[{\"dayOfTheWeek\":2,\"weekNumber\":0}]").toBase64()
                          + "\",\"type\":\"BYTES\"},\"Reminder\":{\"value\":{\"recordName\":\"Reminder/A\"},\"type\":\"REFERENCE\"}}}]}");
        }
        const QByteArray note = "\"recordType\":\"Note\",\"fields\":{\"TitleEncrypted\":{\"value\":\"" + QByteArray("Lista").toBase64()
            + "\",\"type\":\"ENCRYPTED_BYTES\"},\"ModificationDate\":{\"value\":1735776000000}";
        if (p.endsWith("/modify")) {
            created = b;
            return answer(modifyStatus, "", "{\"records\":[{\"recordName\":\"NEW-1\",\"recordType\":\"Note\",\"fields\":{}}]}");
        }
        if (p.endsWith("/lookup") && b.contains("ParentFolder"))
            return answer(200, "", b.contains("\"F1\"")
                ? "{\"records\":[{\"recordName\":\"F1\",\"recordType\":\"Folder\",\"fields\":{\"TitleEncrypted\":{\"value\":\"" + QByteArray("Projects").toBase64()
                      + "\",\"type\":\"ENCRYPTED_BYTES\"},\"ParentFolder\":{\"value\":{\"recordName\":\"F0\"}}}},{\"recordName\":\"DefaultFolder-CloudKit\",\"recordType\":\"Folder\",\"fields\":{}}]}"
                : "{\"records\":[{\"recordName\":\"F0\",\"recordType\":\"Folder\",\"fields\":{\"TitleEncrypted\":{\"value\":\"" + QByteArray("Work").toBase64()
                      + "\",\"type\":\"ENCRYPTED_BYTES\"}}}]}");
        if (p.endsWith("/lookup") && b.contains("NEW-1"))
            return answer(200, "", created.isEmpty() ? "{\"records\":[{\"recordName\":\"NEW-1\",\"serverErrorCode\":\"NOT_FOUND\"}]}"
                                                     : "{\"records\":[{\"recordName\":\"NEW-1\"," + note + "}}]}");
        if (p.endsWith("/query"))
            return answer(200, "", "{\"records\":[{\"recordName\":\"N1\"," + note + ",\"Folder\":{\"value\":{\"recordName\":\"F1\"}}}},{\"recordName\":\"N2\"," + note + ",\"Folder\":{\"value\":{\"recordName\":\"DefaultFolder-CloudKit\"}}}},{\"recordName\":\"SAME\"," + note
                          + "}},{\"recordName\":\"LOCK\",\"recordType\":\"PasswordProtectedNote\",\"fields\":{}},"
                            "{\"recordName\":\"TRASH\"," + note + ",\"Folder\":{\"value\":{\"recordName\":\"TrashFolder-CloudKit\"}}}}]}");
        CHECK(!b.contains("SAME") && !b.contains("LOCK"));
        return answer(200, "", "{\"records\":[{\"recordName\":\"N1\"," + note + ",\"TextDataEncrypted\":{\"value\":\"" + noteBody() + "\",\"type\":\"ENCRYPTED_BYTES\"}}},"
                      "{\"recordName\":\"N2\"," + note + ",\"TextDataAsset\":{\"value\":{\"downloadURL\":\"https://cvws.icloud-content.com/B/x?y=1\"}}}}]}");
    }
};

static const IcItem *item(const IcResult &r, const char *record)
{
    for (int i = 0; i < r.items.size(); ++i)
        if (r.items.at(i).record == record)
            return &r.items.at(i);
    return 0;
}

static void testClient()
{
    FakeApple apple;
    IcClient first(&apple, QVariantMap());
    CHECK(first.signIn("me@example.com", "secret") == IcClient::NeedCode);
    CHECK(first.submitCode("000000", "secret") == IcClient::Failed && first.error() == "Wrong code.");
    // The app keeps the unfinished session between the two steps.
    IcClient second(&apple, first.state());
    CHECK(second.sendSms() == IcClient::NeedCode);
    CHECK(second.submitCode("123456", "secret") == IcClient::Ok);
    CHECK(!ttToJson(second.state()).contains("secret"));

    // Stored as JSON and read again.
    bb::data::JsonDataAccess json;
    QVariantMap state = json.loadFromBuffer(ttToJson(second.state())).toMap();

    IcJob job;
    job.state = state;
    job.budgetMs = 60000;
    job.known.insert("Reminder/A", "t0");
    job.known.insert("Reminder/DONE", "t0");
    job.known.insert("Reminder/DEL", "t0");
    job.known.insert("Reminder/MISSING", "t0");
    job.known.insert("Reminder/ODD", "t0");
    job.known.insert("SAME", "1735776000000");
    job.known.insert("TRASH", "1");
    apple.badCookies = true; // Apple's session check is fine but the service wants new cookies
    IcResult r = IcClient(&apple, state).fetch(job);
    CHECK(r.error.isEmpty() && !r.signInAgain);
    CHECK(r.reminders == 2 && r.notes == 3 && r.locked == 1 && r.unreadable == 0 && r.waiting == 0);
    CHECK(r.lists.size() == 2 && r.lists.value("List/L1") == "Home");
    CHECK(r.empty == QStringList("Errands"));
    CHECK(item(r, "Reminder/A") && item(r, "Reminder/A")->repeats == "Repeats every week on Mon");
    CHECK(item(r, "Reminder/B") && item(r, "Reminder/B")->repeats.isEmpty());
    CHECK(item(r, "Reminder/A") && item(r, "Reminder/A")->title == "Fixture Reminder" && item(r, "Reminder/A")->list == "List/L1");
    CHECK(item(r, "Reminder/A")->due.toMSecsSinceEpoch() == 1735862400000LL);
    CHECK(item(r, "Reminder/B")->due == QDateTime(QDate(2025, 1, 3), QTime(0, 0)));
    CHECK(item(r, "Reminder/DONE") && item(r, "Reminder/DONE")->completed && !item(r, "Reminder/DONE")->gone);
    CHECK(item(r, "Reminder/DEL")->gone && item(r, "Reminder/MISSING")->gone && !item(r, "Reminder/ODD"));
    CHECK(item(r, "TRASH")->gone && !item(r, "SAME") && !item(r, "LOCK"));
    const QString text = QString::fromUtf8("\xE2\x98\x91 tej\n\xE2\x98\x90 keny\xC3\xA9r\nk\xC3\xA9p [attachment]");
    CHECK(item(r, "N1")->title == "Lista" && item(r, "N1")->text == text && item(r, "N2")->text == text);

    // Out of time is no error, and the next sync begins with what was left out.
    IcJob slow;
    slow.state = state;
    slow.known.insert("SAME", "1735776000000");
    slow.budgetMs = 1000;
    apple.slowMs = 1100;
    r = IcClient(&apple, state).fetch(slow);
    CHECK(r.error.isEmpty() && r.late && r.next == "List/L1" && r.reminders == 0 && r.items.isEmpty());
    apple.slowMs = 0;
    apple.firstList.clear();
    slow.budgetMs = 60000;
    slow.from = "List/L3";
    apple.calls.clear();
    r = IcClient(&apple, state).fetch(slow);
    CHECK(r.error.isEmpty() && !r.late && r.next.isEmpty() && r.reminders == 2 && r.notes == 3);
    CHECK(apple.firstList == "List/L3");
    slow.from = "List/GONE"; // deleted meanwhile
    r = IcClient(&apple, state).fetch(slow);
    CHECK(!r.late && r.reminders == 2);
    slow.from = "notes";
    r = IcClient(&apple, state).fetch(slow);
    CHECK(!r.late && r.reminders == 2 && r.notes == 3 && item(r, "Reminder/A")->repeats == "Repeats every week on Mon");
    slow.budgetMs = 0;
    r = IcClient(&apple, state).fetch(slow);
    CHECK(r.late && r.next.isEmpty() && r.error.isEmpty()); // the reminders' turn

    job.notes = false;
    apple.calls.clear();
    IcClient(&apple, state).fetch(job);
    CHECK(apple.calls.filter("com.apple.notes").isEmpty());

    // The session has ended: nothing is reported as deleted, and a trusted phone needs no code.
    apple.ended = true;
    r = IcClient(&apple, state).fetch(job);
    CHECK(r.signInAgain && r.items.isEmpty());
    apple.ended = false;
    apple.deviceTrusted = true;
    IcClient again(&apple, r.state);
    CHECK(again.signIn("me@example.com", "secret") == IcClient::Ok);
    // Another account starts from nothing.
    IcClient other(&apple, r.state);
    CHECK(other.signIn("you@example.com", "secret") == IcClient::NeedCode);

    // Only what the user wants: "Work" is left out with the folder in it.
    IcJob some;
    some.state = again.state();
    some.budgetMs = 60000;
    some.known.insert("SAME", "1735776000000");
    some.known.insert("N1", "1");
    some.folders.off.insert("F0");
    some.lists.off.insert("List/L1");
    r = IcClient(&apple, some.state).fetch(some);
    CHECK(r.error.isEmpty() && item(r, "N1") && item(r, "N1")->leftOut && item(r, "N2") && !item(r, "N2")->leftOut);
    CHECK(!item(r, "Reminder/A") && r.lists.size() == 2);
    some.listOnly = true;
    r = IcClient(&apple, some.state).fetch(some);
    CHECK(r.items.isEmpty() && r.lists.size() == 2 && r.folders.value("F1") == "Work > Projects"
          && r.folders.value("DefaultFolder-CloudKit") == "Notes");

    // A note written on the phone.
    IcJob add;
    add.state = r.state = again.state();
    add.budgetMs = 60000;
    add.known.insert("SAME", "1735776000000");
    NewNote n;
    n.uuid = "NEW-1";
    n.title = "Lista";
    n.text = QString::fromUtf8("keny\xC3\xA9r\n\nvaj");
    add.fresh << n;
    r = IcClient(&apple, add.state).fetch(add);
    CHECK(r.error.isEmpty() && r.created.size() == 1 && r.created.first().remote == "NEW-1" && r.notes == 3);
    const QVariantMap record = json.loadFromBuffer(apple.created).toMap().value("operations").toList()
        .value(0).toMap().value("record").toMap();
    const QVariantMap body = record.value("fields").toMap().value("TextDataEncrypted").toMap();
    QString back;
    CHECK(record.value("recordName").toString() == "NEW-1" && icDocumentText(body.value("value").toByteArray(), true, &back));
    CHECK(back.trimmed() == "Lista\n" + n.text);
    // The answer gets lost: it is looked up next time, not made twice.
    apple.modifyStatus = 503;
    r = IcClient(&apple, add.state).fetch(add);
    CHECK(r.created.first().remote.isEmpty() && r.created.first().unclear && r.notes == 3);
    apple.calls.clear();
    add.fresh[0].tried = QDateTime::currentDateTime();
    r = IcClient(&apple, add.state).fetch(add);
    CHECK(r.created.first().remote == "NEW-1" && apple.calls.filter("/modify").isEmpty());
    CHECK(icNoteDocument("x", QString(70000, 'a')).isEmpty());

    // A server Apple would never name gets no cookies.
    state.insert("database", "p01.icloud.com.evil.example");
    apple.calls.clear();
    IcJob evil;
    evil.state = state;
    evil.budgetMs = 60000;
    evil.notes = false;
    r = IcClient(&apple, state).fetch(evil);
    CHECK(apple.calls.size() > 1); // validate names the right one again
}

static QString repeats(int frequency, int interval, const char *week, const char *month)
{
    QVariantMap fields, v;
    v.insert("value", frequency);
    fields.insert("Frequency", v);
    v.insert("value", interval);
    fields.insert("Interval", v);
    v.insert("value", QString::fromLatin1(QByteArray(week).toBase64()));
    fields.insert("DaysOfTheWeek", v);
    v.insert("value", QString::fromLatin1(QByteArray(month).toBase64()));
    fields.insert("DaysOfTheMonth", v);
    QVariantMap rule;
    rule.insert("fields", fields);
    return icRepeats(rule);
}

static void testRepeats()
{
    CHECK(repeats(0, 1, "", "") == "Repeats every day");
    CHECK(repeats(1, 2, "[{\"dayOfTheWeek\":2,\"weekNumber\":0},{\"dayOfTheWeek\":5,\"weekNumber\":0}]", "[]") == "Repeats every 2 weeks on Mon, Thu");
    CHECK(repeats(2, 1, "[]", "[1,15]") == "Repeats every month on day 1, 15");
    CHECK(repeats(2, 1, "[{\"dayOfTheWeek\":2,\"weekNumber\":1}]", "") == "Repeats every month");
    CHECK(repeats(2, 1, "", "[-1]") == "Repeats every month");
    CHECK(repeats(9, 1, "", "") == "Repeats");
}

int main()
{
    setenv("TZ", "Europe/Budapest", 1);
    CHECK(psa_crypto_init() == PSA_SUCCESS);
    testRepeats();
    testSrp();
    testDocuments();
    testClient();
    return result("icloud");
}
