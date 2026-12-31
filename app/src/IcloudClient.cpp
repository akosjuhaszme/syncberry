// SPDX-License-Identifier: MIT
#include "IcloudClient.h"
#include "IcloudCrypto.h"
#include "TickTickParse.h"

#include <QRegExp>
#include <QUrl>
#include <QVariantList>
#include <bb/data/JsonDataAccess>

static const char *kAuthHost = "idmsa.apple.com";
static const char *kSetupHost = "setup.icloud.com";
static const char *kHome = "https://www.icloud.com";
// What icloud.com's own sign-in page sends; Apple's sign-in answers only known values.
static const char *kWidget = "d39ba9916b7251055b22c7f910e2ea796ee65e98b2ddecea8f5dde8d9d1a815d";
static const char *kAgent = "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 "
                            "(KHTML, like Gecko) Version/18.3.1 Safari/605.1.15";
static const char *kBuild = "clientBuildNumber=2534Project66&clientMasteringNumber=2534B22";

static const char *kReminders = "com.apple.reminders";
static const char *kNotes = "com.apple.notes";
static const int kReminderPage = 50;  // small, the background program has little memory
static const int kNotePage = 100;
static const int kNoteBatch = 10;     // notes read at once
static const int kMaxPages = 40;
static const char *const kNotesFirst = "notes"; // IcJob::from, IcResult::next
static const int kMaxText = 20000;    // characters of one note

static QByteArray base64(const std::string &s)
{
    return QByteArray(s.data(), int(s.size())).toBase64();
}

static std::string unbase64(const QVariant &v)
{
    const QByteArray b = QByteArray::fromBase64(v.toString().toLatin1());
    return std::string(b.constData(), b.size());
}

static std::string utf8(const QString &s)
{
    const QByteArray b = s.toUtf8();
    return std::string(b.constData(), b.size());
}

static QVariantMap pair(const char *a, const QVariant &av, const char *b = 0, const QVariant &bv = QVariant())
{
    QVariantMap m;
    m.insert(a, av);
    if (b)
        m.insert(b, bv);
    return m;
}

static bool isUnder(const QString &host, const QString &domain)
{
    return host == domain || host.endsWith("." + domain);
}

IcClient::IcClient(IcTransport *http, const QVariantMap &state)
    : m_http(http), m_state(state)
{
    m_clock.start();
    if (m_state.value("client").toString().isEmpty()) {
        const std::string random = randomBytes(16);
        QString id = QString::fromLatin1(QByteArray(random.data(), int(random.size())).toHex()).leftJustified(32, '0');
        id.insert(20, '-').insert(16, '-').insert(12, '-').insert(8, '-');
        m_state.insert("client", id);
    }
}

// Cookies are kept as "domain|name" -> value.
void IcClient::keepCookies(const QString &host, const QString &line)
{
    const QStringList parts = line.split(';');
    const int eq = parts.first().indexOf('=');
    if (eq <= 0)
        return;
    const QString name = parts.first().left(eq).trimmed(), value = parts.first().mid(eq + 1).trimmed();
    QString domain = host;
    bool expired = value.isEmpty();
    for (int i = 1; i < parts.size(); ++i) {
        const QString key = parts.at(i).section('=', 0, 0).trimmed().toLower();
        const QString v = parts.at(i).section('=', 1).trimmed();
        if (key == "domain" && !v.isEmpty())
            domain = v.startsWith('.') ? v.mid(1).toLower() : v.toLower();
        else if (key == "max-age")
            expired = expired || v.toInt() <= 0;
        else if (key == "expires")
            expired = expired || v.contains(QRegExp("[ -]1970 "));
    }
    if (!isUnder(host, domain) || !domain.contains('.'))
        return;
    QVariantMap cookies = m_state.value("cookies").toMap();
    if (expired)
        cookies.remove(domain + "|" + name);
    else
        cookies.insert(domain + "|" + name, value);
    m_state.insert("cookies", cookies);
}

QString IcClient::cookiesFor(const QString &host) const
{
    QStringList list;
    const QVariantMap cookies = m_state.value("cookies").toMap();
    for (QVariantMap::const_iterator it = cookies.constBegin(); it != cookies.constEnd(); ++it)
        if (isUnder(host, it.key().section('|', 0, 0)))
            list << it.key().section('|', 1) + "=" + it.value().toString();
    return list.join("; ");
}

IcClient::Reply IcClient::send(const char *method, const QString &host, const QString &path,
                               const QStringList &headers, const QByteArray &body)
{
    Reply reply;
    // The addresses of the services come from Apple's answers.
    if (!isUnder(host, "apple.com") && !isUnder(host, "icloud.com") && !isUnder(host, "icloud-content.com")) {
        reply.error = "unexpected server " + host;
        return reply;
    }
    std::vector<std::string> lines;
    for (int i = 0; i < headers.size(); ++i)
        lines.push_back(utf8(headers.at(i)));
    lines.push_back(std::string("User-Agent: ") + kAgent);
    const QString cookies = cookiesFor(host);
    if (!cookies.isEmpty())
        lines.push_back(utf8("Cookie: " + cookies));
    if (body.isEmpty()) // otherwise TlsHttp adds it
        lines.push_back("Content-Type: application/json");
    const TlsHttpResult r = m_http->request(method, utf8(host), utf8(path), lines, std::string(body.constData(), body.size()));

    reply.status = r.error.empty() ? r.status : 0;
    reply.error = QString::fromUtf8(r.error.c_str());
    reply.body = QByteArray(r.body.data(), int(r.body.size()));
    const QStringList head = QString::fromLatin1(r.head.data(), int(r.head.size())).split("\r\n");
    for (int i = 1; i < head.size(); ++i) {
        const QString name = head.at(i).section(':', 0, 0).trimmed().toLower();
        const QString value = head.at(i).section(':', 1).trimmed();
        if (name == "set-cookie")
            keepCookies(host, value);
        else
            reply.headers.insert(name, value);
    }
    if (reply.body.trimmed().startsWith('{')) {
        bb::data::JsonDataAccess access;
        const QVariant v = access.loadFromBuffer(reply.body);
        if (!access.hasError())
            reply.json = v.toMap();
    }
    static const char *const kept[][2] = {
        { "scnt", "scnt" }, { "x-apple-id-session-id", "session" }, { "x-apple-session-token", "token" },
        { "x-apple-twosv-trust-token", "trust" }, { "x-apple-id-account-country", "country" },
        { "x-apple-auth-attributes", "attributes" }
    };
    for (size_t i = 0; i < sizeof kept / sizeof kept[0]; ++i)
        if (host == kAuthHost && !reply.headers.value(kept[i][0]).isEmpty())
            m_state.insert(kept[i][1], reply.headers.value(kept[i][0]));
    return reply;
}

IcClient::Reply IcClient::auth(const char *method, const QString &path, const QVariant &json, bool srp)
{
    const QString client = "auth-" + m_state.value("client").toString();
    // The two password steps accept only their own server as the origin, the others only icloud.com.
    const QString origin = srp ? QString("https://") + kAuthHost : QString(kHome);
    QStringList h;
    h << "Accept: application/json"
      << "Origin: " + origin << "Referer: " + origin + "/"
      << QString("X-Apple-OAuth-Client-Id: ") + kWidget << QString("X-Apple-Widget-Key: ") + kWidget
      << "X-Apple-OAuth-Client-Type: firstPartyAuth"
      << QString("X-Apple-OAuth-Redirect-URI: ") + kHome
      << "X-Apple-OAuth-Require-Grant-Code: true" << "X-Apple-OAuth-Response-Mode: web_message"
      << "X-Apple-OAuth-Response-Type: code"
      << "X-Apple-OAuth-State: " + client << "X-Apple-Frame-Id: " + client;
    static const char *const sent[][2] = {
        { "scnt", "scnt" }, { "session", "X-Apple-ID-Session-Id" }, { "attributes", "X-Apple-Auth-Attributes" }
    };
    for (size_t i = 0; i < sizeof sent / sizeof sent[0]; ++i)
        if (!m_state.value(sent[i][0]).toString().isEmpty())
            h << QString(sent[i][1]) + ": " + m_state.value(sent[i][0]).toString();
    return send(method, kAuthHost, "/appleauth/auth" + path, h, json.isValid() ? ttToJson(json) : QByteArray());
}

IcClient::Reply IcClient::setup(const QString &path, const QVariant &json)
{
    QStringList h;
    h << "Accept: application/json" << QString("Origin: ") + kHome << QString("Referer: ") + kHome + "/";
    return send("POST", kSetupHost, "/setup/ws/1" + path, h, ttToJson(json));
}

// Apple's own words may name the account, so only its error code is shown.
IcClient::Outcome IcClient::fail(const QString &what, const Reply &r)
{
    QVariantList errors = r.json.value("serviceErrors").toList();
    if (errors.isEmpty())
        errors = r.json.value("service_errors").toList();
    const QString code = errors.isEmpty() ? QString() : errors.first().toMap().value("code").toString();
    if (!r.error.isEmpty())
        m_error = what + ": " + r.error;
    else if (code == "-20209")
        m_error = "Apple has locked this account for security reasons. Unlock it at iforgot.apple.com.";
    else if (code == "-21669")
        m_error = "Wrong code.";
    else if (r.status == 429)
        m_error = "Apple asks to wait before trying again. Leave it for an hour.";
    else
        m_error = what + QString(": HTTP %1").arg(r.status) + (code.isEmpty() ? QString() : ", Apple code " + code);
    return Failed;
}

bool IcClient::challenge(const Reply &r, const QString &user, const QString &password, const std::string &a, QVariantMap *proof)
{
    SrpProof p;
    if (!srpProve(utf8(user), utf8(password), utf8(r.json.value("protocol").toString()), unbase64(r.json.value("salt")),
                  unbase64(r.json.value("b")), r.json.value("iteration").toUInt(), a, &p)) {
        m_error = "Apple's sign-in question could not be understood.";
        return false;
    }
    proof->insert("c", r.json.value("c"));
    proof->insert("m1", QString::fromLatin1(base64(p.m1)));
    proof->insert("m2", QString::fromLatin1(base64(p.m2)));
    proof->insert("k", QString::fromLatin1(base64(p.key)));
    return true;
}

static bool wantsEscrow(const QMap<QString, QString> &headers)
{
    return headers.contains("x-apple-edp") || headers.contains("x-apple-pdp");
}

IcClient::Outcome IcClient::signIn(const QString &appleId, const QString &password)
{
    static const char *const old[] = { "scnt", "session", "token", "attributes", "phone" };
    for (size_t i = 0; i < sizeof old / sizeof old[0]; ++i)
        m_state.remove(old[i]);
    if (m_state.value("account").toString() != appleId) { // nothing of another account
        const QVariant client = m_state.value("client");
        m_state.clear();
        m_state.insert("client", client);
        m_state.insert("account", appleId);
    }

    QVariantList protocols;
    protocols << "s2k" << "s2k_fo";
    Reply r;
    std::string a;
    for (int attempt = 0; attempt < 2; ++attempt) {
        a = randomBytes(32);
        const std::string publicA = srpPublic(a);
        if (publicA.empty()) {
            m_error = "The phone could not create a random number.";
            return Failed;
        }
        QVariantMap init = pair("accountName", appleId, "protocols", protocols);
        init.insert("a", QString::fromLatin1(base64(publicA)));
        r = auth("POST", "/signin/init", init, true);
        // Apple refuses the first request of some accounts and takes the second.
        if (r.status != 400 || !r.body.contains("-900007"))
            break;
    }
    if (!r.ok())
        return fail("Starting the sign-in", r);

    QVariantMap proof;
    if (!challenge(r, appleId, password, a, &proof))
        return Failed;
    proof.remove("k"); // only the escrow step has it
    proof.insert("accountName", appleId);
    proof.insert("rememberMe", true);
    QVariantList trusted;
    if (!m_state.value("trust").toString().isEmpty())
        trusted << m_state.value("trust");
    proof.insert("trustTokens", trusted);
    r = auth("POST", "/signin/complete?isRememberMeEnabled=true", proof, true);

    if (r.status == 409 && wantsEscrow(r.headers) && !trusted.isEmpty()) {
        const Outcome o = escrow(password);
        return o == Ok ? accountLogin() : o;
    }
    if (r.status == 409) {
        // Shows the code on the user's Apple devices. If it fails, a text message still works.
        const Reply pushed = auth("PUT", "/verify/trusteddevice/securitycode", QVariant());
        if (!pushed.ok())
            fail("Asking for the code", pushed);
        else
            m_error.clear();
        return NeedCode;
    }
    if (r.status == 412) { // an unfinished step in the account, for example new terms
        const Reply repaired = auth("POST", "/repair/complete", QVariantMap());
        if (!repaired.ok()) {
            m_error = "Apple wants you to finish something in your account first. Sign in at account.apple.com once.";
            return Failed;
        }
        return accountLogin();
    }
    if (r.status == 401 || (r.status == 403 && !r.body.contains("-20209"))) {
        fail("Sign-in", r);
        if (!r.body.contains("-20209"))
            m_error = "Apple did not accept this Apple Account and password.";
        return Failed;
    }
    return r.ok() ? accountLogin() : fail("Finishing the sign-in", r);
}

// Some accounts have to prove the password once more, for their end-to-end encrypted data.
IcClient::Outcome IcClient::escrow(const QString &password)
{
    QVariantList protocols;
    protocols << "s2k" << "s2k_fo";
    const std::string a = randomBytes(32);
    QVariantMap init = pair("accountName", QString(""), "protocols", protocols);
    init.insert("a", QString::fromLatin1(base64(srpPublic(a))));
    Reply r = auth("POST", "/escrow/init", init, true);
    if (!r.ok())
        return fail("Confirming the password", r);
    QVariantMap proof;
    if (!challenge(r, QString(), password, a, &proof))
        return Failed;
    r = auth("POST", "/escrow/complete", proof, true);
    return r.ok() ? Ok : fail("Confirming the password", r);
}

// The first phone number Apple offers, wherever it is in the answer.
static QVariantMap findPhone(const QVariant &v, int depth)
{
    if (depth > 6)
        return QVariantMap();
    if (v.type() == QVariant::List) {
        const QVariantList list = v.toList();
        for (int i = 0; i < list.size(); ++i) {
            const QVariantMap found = findPhone(list.at(i), depth + 1);
            if (!found.isEmpty())
                return found;
        }
        return QVariantMap();
    }
    const QVariantMap m = v.toMap();
    if (m.contains("id") && (m.contains("numberWithDialCode") || m.contains("obfuscatedNumber")))
        return m;
    for (QVariantMap::const_iterator it = m.constBegin(); it != m.constEnd(); ++it) {
        const QVariantMap found = findPhone(it.value(), depth + 1);
        if (!found.isEmpty())
            return found;
    }
    return QVariantMap();
}

IcClient::Outcome IcClient::sendSms()
{
    const Reply options = auth("GET", QString(), QVariant());
    const QVariantMap phone = findPhone(options.json, 0);
    if (phone.isEmpty()) {
        if (options.ok())
            m_error = "Apple named no phone number for this account.";
        else
            fail("Asking for the phone number", options);
        return Failed;
    }
    QVariantMap number = pair("id", phone.value("id"));
    if (phone.contains("nonFTEU"))
        number.insert("nonFTEU", phone.value("nonFTEU"));
    const QVariantMap body = pair("phoneNumber", number, "mode", QString("sms"));
    const Reply r = auth("PUT", "/verify/phone", body);
    if (!r.ok())
        return fail("Asking for a text message", r);
    m_state.insert("phone", number);
    return NeedCode;
}

IcClient::Outcome IcClient::submitCode(const QString &code, const QString &password)
{
    const QVariantMap phone = m_state.value("phone").toMap();
    QVariantMap body = pair("securityCode", pair("code", code));
    if (!phone.isEmpty()) {
        body.insert("phoneNumber", phone);
        body.insert("mode", QString("sms"));
    }
    const Reply r = auth("POST", phone.isEmpty() ? "/verify/trusteddevice/securitycode" : "/verify/phone/securitycode", body);
    // Apple answers a right code with 409 or 412 too, if it wants another step.
    const bool accepted = r.ok()
        || (r.status == 409 && r.json.value("securityCode").toMap().value("valid").toBool())
        || (r.status == 412 && r.headers.contains("x-apple-repair-session-token"));
    if (!accepted)
        return fail("Checking the code", r);
    if (wantsEscrow(r.headers)) {
        const Outcome o = escrow(password);
        if (o != Ok)
            return o;
    }
    m_state.remove("phone");
    return trust();
}

// Lets the next sign-ins go without a code.
IcClient::Outcome IcClient::trust()
{
    const Reply r = auth("GET", "/2sv/trust", QVariant());
    if (!r.ok())
        return fail("Registering this phone", r);
    return accountLogin();
}

// Takes over the addresses of the services; false if Apple named none.
bool IcClient::absorb(const QVariantMap &account)
{
    const QVariantMap info = account.value("dsInfo").toMap();
    if (!info.value("dsid").toString().isEmpty())
        m_state.insert("dsid", info.value("dsid").toString());
    const QString url = account.value("webservices").toMap().value("ckdatabasews").toMap().value("url").toString();
    if (url.startsWith("https://"))
        m_state.insert("database", url.mid(8).section('/', 0, 0).remove(":443"));
    return !m_state.value("database").toString().isEmpty() && !m_state.value("dsid").toString().isEmpty();
}

IcClient::Outcome IcClient::accountLogin()
{
    QVariantMap body = pair("accountCountryCode", m_state.value("country").toString(),
                            "dsWebAuthToken", m_state.value("token").toString());
    body.insert("extended_login", true);
    body.insert("trustToken", m_state.value("trust").toString());
    const Reply r = setup("/accountLogin", body);
    if (!r.ok()) {
        if (r.json.contains("domainToUse")) {
            m_error = "Apple keeps this account on its servers for mainland China, which SyncBerry does not support.";
            return Failed;
        }
        fail("Opening iCloud", r);
        return r.status == 401 || r.status == 403 || r.status == 409 || r.status == 421 ? SignInAgain : Failed;
    }
    if (r.json.value("termsUpdateNeeded").toBool()) {
        m_error = "Apple has new iCloud terms. Accept them once at icloud.com, then try again.";
        return Failed;
    }
    if (!absorb(r.json)) {
        m_error = "This account has no iCloud database.";
        return Failed;
    }
    // The sign-in itself is over; what remains renews the session.
    static const char *const old[] = { "scnt", "session", "attributes" };
    for (size_t i = 0; i < sizeof old / sizeof old[0]; ++i)
        m_state.remove(old[i]);
    return Ok;
}

IcClient::Outcome IcClient::open()
{
    if (m_state.value("token").toString().isEmpty())
        return SignInAgain;
    const Reply r = setup("/validate", QVariant()) /* sends null */;
    if (r.ok() && absorb(r.json))
        return Ok;
    if (r.status == 0 || r.status == 429 || r.status >= 500)
        return fail("Checking the iCloud session", r);
    return accountLogin();
}

static QVariantMap filter(const char *field, const char *type, const QVariant &value)
{
    QVariantMap f = pair("comparator", QString("EQUALS"), "fieldName", QString(field));
    f.insert("fieldValue", pair("type", QString(type), "value", value));
    return f;
}

static QVariantMap zoneId(const char *name)
{
    return pair("zoneName", QString(name), "zoneType", QString("REGULAR_CUSTOM_ZONE"));
}

IcClient::Reply IcClient::query(const char *container, const char *operation, const QVariantMap &body)
{
    QStringList h;
    h << "Accept: application/json" << QString("Origin: ") + kHome << QString("Referer: ") + kHome + "/";
    const QString path = QString("/database/1/%1/production/private/records/%2?remapEnums=true&getCurrentSyncToken=true&")
                             .arg(container, operation)
        + kBuild + "&clientId=" + m_state.value("client").toString() + "&dsid=" + m_state.value("dsid").toString();
    Reply r = send("POST", m_state.value("database").toString(), path, h, ttToJson(body));
    // A service may refuse the cookies although Apple's session check accepts them.
    if (r.status == 401 || r.status == 421) {
        const Reply refused = r;
        if (accountLogin() == Ok)
            r = send("POST", m_state.value("database").toString(), path, h, ttToJson(body));
        if (!r.ok())
            return refused;
    }
    return r;
}

// The text of a long note is a file of its own.
QByteArray IcClient::longText(const QVariantMap &record)
{
    const QString url = icField(record, "TextDataAsset").toMap().value("downloadURL").toString();
    if (!url.startsWith("https://"))
        return QByteArray();
    const QString host = url.mid(8).section('/', 0, 0).remove(":443");
    QStringList h;
    h << QString("Origin: ") + kHome << QString("Referer: ") + kHome + "/";
    const Reply r = send("GET", host, "/" + url.mid(8).section('/', 1), h, QByteArray());
    return r.ok() ? r.body.toBase64() : QByteArray();
}

bool IcClient::readable(const Reply &r, const char *what, IcResult *result)
{
    if (r.ok() && r.json.contains("records"))
        return true;
    QString code = r.json.value("serverErrorCode").toString();
    if (r.status == 401 || r.status == 421) {
        result->signInAgain = true;
        result->error = "Apple ended the session.";
    } else if (r.status == 423 || code == "ACCESS_DENIED") {
        result->error = QString("%1: Apple denied access. If Advanced Data Protection is on for this account, "
                                "SyncBerry cannot read it.").arg(what);
    } else if (code == "ZONE_NOT_FOUND") {
        result->error = QString("%1: not used in this account yet, or never updated on an iPhone.").arg(what);
    } else {
        fail(what, r);
        result->error = m_error + (code.isEmpty() ? QString() : ", " + code);
    }
    return false;
}

bool IcClient::lookup(const char *container, const char *zone, const QStringList &records, const QStringList &keys,
                      IcResult *result, QVariantList *out)
{
    QVariantList names;
    for (int i = 0; i < records.size(); ++i)
        names << pair("recordName", records.at(i));
    QVariantMap body = pair("records", names, "zoneID", zoneId(zone));
    if (!keys.isEmpty())
        body.insert("desiredKeys", keys);
    const Reply r = query(container, "lookup", body);
    if (!readable(r, container == kNotes ? "Notes" : "Reminders", result))
        return false;
    *out = r.json.value("records").toList();
    return true;
}

// A record Apple does not have any more. Any other error says nothing about it.
static bool isMissing(const QVariantMap &record)
{
    const QString code = record.value("serverErrorCode").toString();
    return code == "NOT_FOUND" || code == "UNKNOWN_ITEM";
}

bool IcClient::fetchReminders(const IcJob &job, IcResult *result)
{
    QStringList open;
    QString marker;
    for (int page = 0; page < kMaxPages; ++page) {
        if (!timeLeft(job)) {
            result->late = true;
            return true;
        }
        QVariantMap body = pair("query", pair("recordType", QString("Lists")), "zoneID", zoneId("Reminders"));
        body.insert("resultsLimit", kReminderPage);
        if (!marker.isEmpty())
            body.insert("continuationMarker", marker);
        const Reply r = query(kReminders, "query", body);
        if (!readable(r, "Reminders", result))
            return false;
        const QVariantList records = r.json.value("records").toList();
        for (int i = 0; i < records.size(); ++i) {
            const QVariantMap m = records.at(i).toMap();
            if (m.value("recordType").toString() != "List" || icField(m, "Deleted").toInt() || icField(m, "IsGroup").toInt())
                continue;
            open << m.value("recordName").toString();
            result->lists.insert(open.last(), icText(m, "Name"));
        }
        marker = r.json.value("continuationMarker").toString();
        if (marker.isEmpty())
            break;
    }

    if (job.listOnly)
        return true;
    for (int i = open.size() - 1; i >= 0; --i)
        if (!job.lists.allows(open.at(i)))
            open.removeAt(i);

    // Begins where the last sync ran out of time, or the last lists would never get their turn.
    for (int i = open.indexOf(job.from); i > 0; --i)
        open << open.takeFirst();

    QSet<QString> seen;
    for (int l = 0; l < open.size(); ++l) {
        QVariantList filters;
        filters << filter("List", "REFERENCE", pair("recordName", open.at(l), "action", QString("VALIDATE")))
                << filter("includeCompleted", "INT64", 0) << filter("LookupValidatingReference", "INT64", 1);
        marker.clear();
        const int before = result->reminders, itemsBefore = result->items.size();
        for (int page = 0; page < kMaxPages; ++page) {
            if (!timeLeft(job)) {
                result->late = true;
                result->next = open.at(l);
                // Not half a list: the repetition of a reminder can be on a later page.
                result->items.erase(result->items.begin() + itemsBefore, result->items.end());
                result->reminders = before;
                return true;
            }
            QVariantMap body = pair("query", pair("recordType", QString("reminderList"), "filterBy", filters),
                                    "zoneID", zoneId("Reminders"));
            body.insert("resultsLimit", kReminderPage);
            if (!marker.isEmpty())
                body.insert("continuationMarker", marker);
            const Reply r = query(kReminders, "query", body);
            if (!readable(r, "Reminders", result))
                return false;
            const QVariantList records = r.json.value("records").toList();
            for (int i = 0; i < records.size(); ++i) {
                const QVariantMap m = records.at(i).toMap();
                if (m.value("recordType").toString() == "RecurrenceRule" && !icField(m, "Deleted").toInt())
                    result->repeats.insert(icReference(m, "Reminder"), icRepeats(m));
                if (m.value("recordType").toString() != "Reminder")
                    continue;
                IcItem item = icParseReminder(m);
                if (item.list != open.at(l) || item.gone || seen.contains(item.record))
                    continue;
                seen.insert(item.record);
                ++result->reminders;
                if (job.skip.contains(item.record))
                    continue;
                if (!item.readable) {
                    ++result->unreadable;
                    if (job.known.contains(item.record))
                        continue; // keep what the phone has
                }
                result->items << item;
            }
            marker = r.json.value("continuationMarker").toString();
            if (marker.isEmpty())
                break;
        }
        if (result->reminders == before)
            result->empty << result->lists.value(open.at(l));
    }

    // What is on the phone but not open any more: completed, deleted or moved.
    QStringList rest;
    for (QMap<QString, QString>::const_iterator it = job.known.constBegin(); it != job.known.constEnd(); ++it)
        if (it.key().startsWith("Reminder/") && !seen.contains(it.key()))
            rest << it.key();
    for (int from = 0; from < rest.size(); from += kReminderPage) {
        if (!timeLeft(job)) {
            result->late = true; // the next sync looks again
            break;
        }
        QVariantList records;
        if (!lookup(kReminders, "Reminders", rest.mid(from, kReminderPage), QStringList(), result, &records))
            return false;
        for (int i = 0; i < records.size(); ++i) {
            const QVariantMap m = records.at(i).toMap();
            IcItem item = icParseReminder(m);
            if (isMissing(m))
                item.gone = true;
            else if (m.contains("serverErrorCode") || (!item.gone && job.known.value(item.record) == item.stamp))
                continue;
            else if (!item.gone && !item.readable) {
                ++result->unreadable;
                continue;
            }
            result->items << item;
        }
    }
    return true;
}

static QVariantMap typed(const char *type, const QVariant &value)
{
    return pair("type", QString(type), "value", value);
}

// Only ever adds a record of its own, nothing that exists is changed.
NewNoteResult IcClient::createNote(const NewNote &note, bool *stop, IcResult *result)
{
    NewNoteResult out;
    out.note = note;
    out.unclear = note.tried.isValid();
    if (out.unclear) { // the answer to an earlier attempt got lost: Apple may have it
        const Reply r = query(kNotes, "lookup", pair("records", QVariantList() << pair("recordName", note.uuid), "zoneID", zoneId("Notes")));
        const QVariantMap found = r.json.value("records").toList().value(0).toMap();
        if (!readable(r, "Notes", result) || (found.contains("serverErrorCode") && !isMissing(found))) {
            out.problem = result->error.isEmpty() ? QString("Apple gave no clear answer") : result->error;
            *stop = true;
            return out;
        }
        if (!isMissing(found) && found.value("recordName").toString() == note.uuid) {
            out.remote = note.uuid;
            out.stamp = icParseNote(found).stamp;
            return out;
        }
        out.unclear = false;
    }
    const QByteArray document = icNoteDocument(note.title, note.text);
    if (document.isEmpty()) {
        out.problem = "it is too long";
        out.keepTrying = false;
        return out;
    }
    const qint64 now = QDateTime::currentDateTime().toMSecsSinceEpoch();
    QString snippet = note.text.simplified().left(200);
    if (snippet.isEmpty())
        snippet = "No additional text";
    QVariantMap folder = pair("recordName", QString("DefaultFolder-CloudKit"), "action", QString("VALIDATE"));
    folder.insert("zoneID", zoneId("Notes"));
    QVariantMap fields;
    fields.insert("CreationDate", typed("TIMESTAMP", now));
    fields.insert("ModificationDate", typed("TIMESTAMP", now));
    fields.insert("TitleEncrypted", typed("ENCRYPTED_BYTES", QString::fromLatin1(note.title.toUtf8().toBase64())));
    fields.insert("SnippetEncrypted", typed("ENCRYPTED_BYTES", QString::fromLatin1(snippet.toUtf8().toBase64())));
    fields.insert("TextDataEncrypted", typed("ENCRYPTED_BYTES", QString::fromLatin1(document)));
    fields.insert("Folder", typed("REFERENCE", folder));
    fields.insert("Folders", typed("REFERENCE_LIST", QVariantList() << folder));
    QVariantMap record = pair("recordName", note.uuid, "recordType", QString("Note"));
    record.insert("createShortGUID", true);
    record.insert("parent", pair("recordName", QString("DefaultFolder-CloudKit")));
    record.insert("fields", fields);
    const QVariantMap operation = pair("operationType", QString("create"), "record", record);
    const Reply r = query(kNotes, "modify", pair("operations", QVariantList() << operation, "zoneID", zoneId("Notes")));
    const QVariantMap made = r.json.value("records").toList().value(0).toMap();
    QString code = made.value("serverErrorCode").toString();
    if (code.isEmpty())
        code = r.json.value("serverErrorCode").toString();
    if (r.ok() && code.isEmpty() && made.value("recordName").toString() == note.uuid) {
        out.remote = note.uuid;
        out.stamp = QString::number(now);
        return out;
    }
    if (!code.isEmpty()) {
        out.problem = "Apple answered " + code;
        out.keepTrying = code != "BAD_REQUEST";
    } else {
        fail("Making the note", r);
        out.problem = m_error;
        out.unclear = r.ok() || r.status == 0 || r.status >= 500;
        out.keepTrying = r.status != 400;
        *stop = true;
    }
    return out;
}

void IcClient::createNotes(IcJob *job, IcResult *result)
{
    bool stop = false;
    for (int i = 0; i < job->fresh.size(); ++i) {
        NewNoteResult made;
        if (stop || !timeLeft(*job)) {
            made.note = job->fresh.at(i);
            made.unclear = made.note.tried.isValid();
            made.problem = "left for the next sync";
        } else {
            made = createNote(job->fresh.at(i), &stop, result);
        }
        if (!made.remote.isEmpty())
            job->known.insert(made.remote, made.stamp); // no need to read it back now
        result->created << made;
    }
}

// Names of the given folders and of those they are in.
bool IcClient::fetchFolders(const QSet<QString> &used, IcResult *result, QMap<QString, QString> *parents)
{
    QStringList next = used.toList();
    QMap<QString, QString> names;
    for (int depth = 0; depth < 10 && !next.isEmpty(); ++depth) {
        QVariantList records;
        if (!lookup(kNotes, "Notes", next, QStringList() << "TitleEncrypted" << "ParentFolder", result, &records))
            return false;
        next.clear();
        for (int i = 0; i < records.size(); ++i) {
            const QVariantMap m = records.at(i).toMap();
            const QString id = m.value("recordName").toString(), parent = icReference(m, "ParentFolder");
            QString name = icText(m, "TitleEncrypted").simplified();
            if (name.isEmpty())
                name = id.startsWith("DefaultFolder") ? "Notes" : "Folder without a name";
            names.insert(id, name);
            parents->insert(id, parent);
            if (!parent.isEmpty() && !names.contains(parent) && !next.contains(parent))
                next << parent;
        }
    }
    for (QMap<QString, QString>::const_iterator it = names.constBegin(); it != names.constEnd(); ++it) {
        QString name = it.value(), up = parents->value(it.key());
        for (int depth = 0; depth < 10 && names.contains(up); ++depth) {
            name = names.value(up) + " > " + name;
            up = parents->value(up);
        }
        result->folders.insert(it.key(), name);
    }
    return true;
}

bool IcClient::fetchNotes(const IcJob &job, IcResult *result)
{
    QStringList keys;
    keys << "TitleEncrypted" << "ModificationDate" << "Deleted" << "Folder" << "Folders";
    QVariantMap search = pair("recordType", QString("SearchIndexes"));
    search.insert("filterBy", QVariantList() << filter("indexName", "STRING", QString("recents")));
    search.insert("sortBy", QVariantList() << pair("fieldName", QString("modTime"), "ascending", false));

    QStringList wanted;
    QSet<QString> seen, used;
    QList<IcItem> listed;
    QString marker;
    for (int page = 0; page < kMaxPages; ++page) {
        if (!timeLeft(job)) {
            result->late = true;
            // After two attempts in a row the reminders get their turn again.
            result->next = job.from == kNotesFirst ? QString() : QString(kNotesFirst);
            break;
        }
        QVariantMap body = pair("query", search, "zoneID", zoneId("Notes"));
        body.insert("desiredKeys", keys);
        body.insert("resultsLimit", kNotePage);
        if (!marker.isEmpty())
            body.insert("continuationMarker", marker);
        const Reply r = query(kNotes, "query", body);
        if (!readable(r, "Notes", result))
            return false;
        const QVariantList records = r.json.value("records").toList();
        for (int i = 0; i < records.size(); ++i) {
            const QVariantMap m = records.at(i).toMap();
            const IcItem note = icParseNote(m);
            if (note.record.isEmpty() || seen.contains(note.record) || m.contains("serverErrorCode"))
                continue;
            seen.insert(note.record);
            if (m.value("recordType").toString() == "PasswordProtectedNote")
                ++result->locked;
            if (note.gone) {
                if (job.known.contains(note.record))
                    result->items << note;
                continue;
            }
            ++result->notes;
            listed << note;
            if (!note.list.isEmpty())
                used.insert(note.list);
        }
        marker = r.json.value("continuationMarker").toString();
        if (marker.isEmpty())
            break;
    }
    QMap<QString, QString> parents;
    if ((job.listOnly || !job.folders.all()) && !used.isEmpty() && !fetchFolders(used, result, &parents))
        return false;
    if (job.listOnly)
        return true;
    for (int i = 0; i < listed.size(); ++i) {
        IcItem note = listed.at(i);
        QStringList way(note.record);
        for (QString up = note.list; !up.isEmpty() && !way.contains(up); up = parents.value(up))
            way << up;
        if (!job.folders.allows(way)) {
            note.leftOut = true;
            if (job.known.contains(note.record))
                result->items << note;
        } else if (!job.skip.contains(note.record) && (!job.known.contains(note.record) || job.known.value(note.record) != note.stamp)) {
            wanted << note.record;
        }
    }
    // Notes the list does not name are asked for one by one, never assumed to be deleted.
    if (marker.isEmpty() && !seen.isEmpty())
        for (QMap<QString, QString>::const_iterator it = job.known.constBegin(); it != job.known.constEnd(); ++it)
            if (!it.key().startsWith("Reminder/") && !seen.contains(it.key()))
                wanted << it.key();

    keys << "TextDataEncrypted" << "TextDataAsset";
    for (int from = 0; from < wanted.size(); from += kNoteBatch) {
        if (!timeLeft(job)) {
            result->waiting = wanted.size() - from;
            if (result->next.isEmpty() && job.from != kNotesFirst)
                result->next = kNotesFirst;
            break;
        }
        QVariantList records;
        if (!lookup(kNotes, "Notes", wanted.mid(from, kNoteBatch), keys, result, &records))
            return false;
        for (int i = 0; i < records.size(); ++i) {
            QVariantMap m = records.at(i).toMap();
            IcItem note = icParseNote(m);
            if (!note.gone && !note.readable) {
                const QByteArray text = longText(m);
                if (!text.isEmpty()) {
                    QVariantMap fields = m.value("fields").toMap();
                    fields.insert("TextDataEncrypted", pair("value", QString::fromLatin1(text)));
                    m.insert("fields", fields);
                    note = icParseNote(m);
                }
            }
            if (isMissing(m)) {
                note.gone = true;
            } else if (m.contains("serverErrorCode")) {
                ++result->unreadable;
                continue;
            } else if (!note.gone && !note.readable) {
                ++result->unreadable;
                if (job.known.contains(note.record))
                    continue; // keep what the phone has
                note.text = "[This note could not be read]";
            }
            if (note.text.size() > kMaxText)
                note.text = note.text.left(kMaxText) + "\n[The note is longer, the rest is only in Apple Notes]";
            result->items << note;
        }
    }
    return true;
}

IcResult IcClient::fetch(const IcJob &given)
{
    m_clock.restart();
    IcJob job = given;
    IcResult result;
    const Outcome o = open();
    if (o == Ok && job.notes && !job.listOnly) {
        createNotes(&job, &result);
        if (!result.signInAgain)
            result.error.clear(); // told with the note
    }
    if (o == Ok && !result.signInAgain) {
        const bool notesFirst = job.notes && job.from == kNotesFirst;
        QString first;
        if (notesFirst) {
            fetchNotes(job, &result);
            first = result.error;
            result.error.clear();
        }
        if (!result.signInAgain && (fetchReminders(job, &result) || !result.signInAgain)) {
            // Only now, because a rule may come on a later page than its reminder.
            for (int i = 0; i < result.items.size(); ++i)
                if (result.repeats.contains(result.items.at(i).record))
                    result.items[i].repeats = result.repeats.value(result.items.at(i).record);
            if (job.notes && !notesFirst) {
                first = result.error;
                result.error.clear();
                // Reminders that ran out of time go on first next time, whatever the notes say.
                const QString next = result.next;
                fetchNotes(job, &result);
                if (!next.isEmpty())
                    result.next = next;
            }
        }
        if (!first.isEmpty())
            result.error = result.error.isEmpty() ? first : first + "\n" + result.error;
    } else if (o != Ok) {
        result.signInAgain = o == SignInAgain;
        result.error = o == SignInAgain ? QString("Apple ended the session.") : m_error;
    }
    result.state = m_state;
    return result;
}
