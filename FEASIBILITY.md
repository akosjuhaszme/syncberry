# Teendőkezelés BB10-en: megvalósíthatósági kutatás

*2026-12-08. Csak ingyenes megoldások. Kód nincs, ez döntés-előkészítés.*

## Rövid válasz

Nem kell új teendőkezelő app. A cél: a gyári **Remember** app maradjon a felület, mögé egy saját **háttérszinkron-szolgáltatás** (headless .bar) kerüljön, ami a Remember adatbázisát (BB10 PIM „Notebook” API) összeköti egy vagy több külső szolgáltatással API-n keresztül. Első célpont: **Todoist**, második: **Vikunja** (CalDAV vagy REST).

**Frissítés 2026-12-08:** Akos kipróbálta, az Outlook.com/Office fiók felvétele a Passporton nem sikerült. A gyári Exchange-út tehát kiesett, marad a saját szinkronszolgáltatás.

## 1. Mit tud a BB10 gyárilag?

| Út | Teendők a Remember-be | Állapot 2026-ban |
|---|---|---|
| **Exchange ActiveSync (Outlook.com / Office 365)** | Igen, ez volt a „régen Office-szal működött” út. Outlook.com-nál a feladatok szinkronizálódtak (a jegyzetek nem). | **Kockázatos.** A Microsoft 2026. március 1-jétől az Exchange Online-ban letiltja a 16.1 alatti EAS klienseket; a BB10 csak EAS 14.1-ig tud. Az Outlook.com is Exchange Online-on fut, így valószínűleg ez is érintett, de eszközön kell ellenőrizni. |
| **CalDAV (BB10 beépített)** | **Nem.** A BB10 CalDAV-fiókja csak naptárt szinkronizál, a VTODO feladatokat nem viszi a Remember-be (ownCloud-felhasználók tapasztalata). | Nem jó út. |
| **Google (Gmail fiók)** | Nem, a Google Sync (EAS) rég megszűnt magánfiókoknál. | Nem jó út. |
| **Evernote-integráció** | Jegyzetekre szólt, lásd a jegyzetes kutatást. | Gyakorlatilag halott. |

**Teszt Akosnak (0 fejlesztés):** Passporton új Outlook.com/Microsoft fiók hozzáadása, „Tasks” szinkron bekapcsolva. Ha 2026-ban még szinkronizál, a Microsoft To Do lehet a legolcsóbb megoldás. Ha nem (várható), marad a saját szinkronszolgáltatás.

## 2. Saját szinkronszolgáltatás (javasolt)

**Hogyan:** a Cascades SDK `bb::pim::notebook` API-ja (NotebookService, Notebook, NotebookEntry) harmadik fél appnak is engedi a Remember bejegyzéseinek olvasását/írását (`access_pimdomain_notebooks` jogosultság). A Remember feladat = NotebookEntry státusszal (nem teendő / nyitott / kész), határidővel, emlékeztetővel, leírással. Egy headless .bar (BB10.2+) a háttérben futhat, figyelheti a változásokat és időzítve szinkronizálhat.

**Felépítés:**
- egy közös szinkronmag (mezőleképezés, ütközéskezelés, „utolsó szinkron” token, offline sor),
- szolgáltatónként egy adapter (Todoist, Vikunja, később To Do / Google Tasks),
- egy kis beállító UI (fiók hozzáadása, melyik lista melyik Remember-mappába megy),
- **ugyanez a mag szolgálja ki a jegyzeteket is** (a Remember-ben a jegyzet is NotebookEntry), ezért a két kutatás egy közös appba fut ki.

**Kockázatok / ellenőrizendő (spike, 1-2 nap):**
1. Létrehozható-e saját Notebook (mappa) saját fiók alatt, és látja-e a Remember? Ha nem, a helyi fiók alatti mappa is jó.
2. Kap-e a headless app értesítést a Remember-beli változásról (NotebookService jelek), vagy pollingolni kell.
3. TLS: a BB10 régi TLS-e miatt az openberry-maps mbedTLS rétegét (GPL-3) kell újrahasznosítani, mint a felhős kliensnél.
4. Fordító: C++03, kivételek nélkül, ez a JSON/iCal parsernél számít.

## Spike eredménye (2026-12-11, Passport, OS 10.3.3)
A `spike/` próba-.bar a Passporton futott:
- 3 gyári mappa: „Unfiled Entries - Tasks” (18:1, alapértelmezett), „Unfiled Entries - Notes” (18:2), „Flagged Messages” (18:3, nem írható).
- **Saját mappa létrehozása: siker** (`addNotebook`, a gyári fiók alatt, id 18:4). **Feladat írása: siker** határidővel. A bejegyzések a Remember-ben megjelentek.
- **Változásjelek működnek:** a Remember-ben kipipált feladatnál azonnal jött „módosítva” jel, és az adatbázis-revízió is olvasható. Ez a kétirányú szinkron alapja.
- **Jegyzet vagy feladat (v0.0.2):** azt, hogy egy bejegyzés jegyzet vagy feladat, a *mappa* dönti el, nem a státusz. A saját mappába írt bejegyzés mindig feladat lesz, még utólagos `setNotebookEntryStatus(NotActionable)` után is. A gyári „Unfiled Entries - Notes” mappába írt bejegyzés jegyzet lesz, és a Remember is jegyzetként mutatja („Note - BlackBerry 10 Device”). **Terv:** TickTick-listák → saját feladatmappák, Notion-jegyzetek → a gyári Notes mappa (a Notion-oldal/-adatbázis neve címkében vagy a címben).
- **Kódolás:** Qt 4-ben be kell állítani az UTF-8 kodeket a C-sztringekhez. A v0.0.2-ben javítva, az ékezetek rendben vannak.
- **A spike-kal minden fő kockázat lezárult.**

## TickTick jegyzetek (2026-12-11)
- A TickTick a jegyzeteket **listaszinten** különbözteti meg: az Open API-ban a projekt (lista) `kind` mezője `"TASK"` vagy `"NOTE"` (Create Project leírás). A feladatoknak is van `kind` mezőjük (a hivatalos példában `"TEXT"`, a nem hivatalos kliensek szerint a jegyzetlistákban `"NOTE"`, a pipálós listás feladatoknál pedig `"CHECKLIST"`). Ezt egy valós fiókon kell ellenőrizni.
- Hivatalos végpontok: `GET /open/v1/project` (listák), `GET /open/v1/project/{id}/data` (lista + feladatai), és van végpont a kész feladatok listázására is.
- **Ez pontosan illik a Remember-modellhez:** `kind=TASK` lista → saját Remember feladatmappa, `kind=NOTE` lista → a gyári Notes mappa (a lista neve címkeként). Így a TickTick egymagában lefedheti a teendőket *és* a jegyzeteket, a Notion pedig opcionális második jegyzetforrás lesz.

## 3. Szolgáltatások összevetése (teendők)

| Szolgáltatás | API | Ingyenes? | Auth BB10-ről | Megjegyzés |
|---|---|---|---|---|
| **Todoist** (Akos kedvence) | Unified API v1 (REST + Sync, inkrementális sync tokennel) | Igen, a Beginner csomagban is van API (5 projekt, projektenként 300 feladat) | Személyes API token bemásolva (legegyszerűbb) vagy OAuth | Nincs CalDAV, saját adapter kell. A Sync végpont pont erre való: egy kérés = sok változás. **1. célpont.** |
| **TickTick** (2026-12-09) | Hivatalos Open API v1 (`api.ticktick.com/open/v1`), OAuth2, `tasks:read`/`tasks:write` | Igen, ingyenes fiókkal is (a fiók limitjei: kb. 9 lista, listánként 99 feladat) | OAuth: a fejlesztői portálon saját app (Client ID/Secret), átirányítási URL kell, BB10-en kódbemásolós megoldással | Szűkebb, mint a Todoisté: projektenként a nyitott feladatok lekérése és CRUD van, de **nincs inkrementális sync token**, és a kész feladatok listázása korlátos. Működik, de több kérés és egyszerűbb ütközéskezelés. Egyenrangú alternatíva a Todoist mellett, ha Akos azt választja. |
| **Vikunja** (most használt, privát) | CalDAV (VTODO, „early alpha”) + teljes REST API | Igen, saját szerver | API token (`tk_`, CalDAV jogosultsággal) | REST-tel stabilabb, mint az alfás CalDAV. **2. célpont.** |
| **Microsoft To Do** | Graph `/me/todo/lists` | Igen | Device code flow | Az app-regisztrációhoz Entra tenant kell (ugyanaz a gond, mint a OneDrive-nál a bb-cloud-research-ben). Ha az EAS-teszt működik, nem kell. |
| **Google Tasks** | Tasks API v1 | Igen, bőkezű kvóta | OAuth (loopback vagy kód bemásolása) | Egyszerű modell (lista + feladat), jó 3. adapter. |
| **Dropbox / MEGA / Proton / Google Drive** | Csak fájltár | | | Nincs bennük teendő-szolgáltatás. Elvileg lehetne egy `todo.txt` / Markdown fájl a drive-on, de ezzel elveszne az okos teendőkezelő (Todoist) előnye. Csak tartalékként. |

## Döntés (Akos, 2026-12-09)
Teendők: **TickTick** (Todoist helyett). Jegyzetek: **Notion**.

## 4. Javasolt sorrend

1. ~~Akos: Outlook.com EAS-teszt~~ – nem sikerült (2026-12-08), ez az út kiesett.
2. Spike: Notebook API próba-.bar, ami létrehoz egy mappát és egy feladatot a Remember-ben (Gemini-feladatnak jó, jól körülhatárolt).
3. Todoist adapter, egyirányú (Todoist → Remember), aztán kétirányú.
4. Vikunja adapter.
5. Opcionálisan To Do / Google Tasks.

## Nyitott kérdések Akosnak
- Todoist-fiókod ingyenes vagy Pro? (Ingyenesen 5 projekt a határ.)
- Kell-e Vikunja, vagy átállnál Todoistra, ha az működik a telefonon?
- A teendők és jegyzetek egy közös appban legyenek (javasolt)?

## Források
- [Remember + CalDAV nem szinkronizál (ownCloud fórum)](https://central.owncloud.org/t/blackberry-10-remember-tasks-and-notes/6726)
- [Remember szinkron EAS-en: Outlook.com feladat igen, jegyzet nem (CrackBerry)](https://forums.crackberry.com/blackberry-10-os-f269/syncing-remember-notes-via-exchange-eas-not-working-1172342/)
- [Exchange Online: EAS 16.1 alatt tiltás 2026-03-01-től (Office365ITPros)](https://office365itpros.com/2025/12/16/exchange-activesync-161/)
- [BB10 10.2.1: EAS 14.1 támogatás (LSUHSC PDF)](https://www.lsuhsc.edu/admin/it/email/Documents/BlackBerry_10_2_1_Changes.pdf)
- [Todoist API v1](https://developer.todoist.com/api/v1/), [Todoist API hozzáférés 2026 (Activepieces)](https://www.activepieces.com/blog/todoist-api-authentication-limits-and-access-2026)
- [Vikunja CalDAV dokumentáció](https://vikunja.io/docs/caldav)
- [Microsoft To Do Graph API](https://learn.microsoft.com/graph/todo-concept-overview)
- [Google Tasks API kvóták](https://developers.google.com/tasks/pricing)
- [BB10 Hub/headless integrációs tippek](https://hecgeek.blogspot.com/2014/05/tips-for-hub-integration-on-blackberry.html)
- [Cascades minták (accounts, PIM)](https://blackberry.github.io/Cascades-Samples/accounts.html)
