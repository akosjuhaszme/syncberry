# SyncBerry (v0.4)

TickTick → BlackBerry 10 Remember, natív Cascades app. Visszafelé a kipipálás, a szerkesztés, a törlés és az új feladat megy.

- Belépés: TickTick személyes API token (web: Beállítások > Fiók > API Token), az app a telefonon tárolja.
- Feladatlisták → saját Remember mappák („TickTick: <lista>”), NOTE típusú listák és a feladatlistákban lévő egyes jegyzetek (task `kind` = `NOTE`) → gyári „Unfiled Entries - Notes” mappa. A korábban feladatként áthozott jegyzeteket a következő szinkron áthelyezi.
- Címkék → `#címke` sor a bejegyzés szövegének végén (a BB10 notebook API-ban nincs címkekezelés).
- A TickTickben kész feladat a Rememberben is kész lesz, a TickTickben törölt feladat a Rememberből is törlődik. Kivétel: amit közben a telefonon átírtál, az megmarad; amihez a telefonon csatolmány tartozik, az csak kész lesz; a már kész bejegyzés a telefonon marad.
- Törlés a telefonon (bekapcsolt visszaírással): a feladat a TickTickből is törlődik, kész feladatnál is. Ha közben a TickTickben változott, visszajön a telefonra. Háromnál több törlésnél, ha egyszerre legalább a fele eltűnne, ismétlődő feladatnál és bizonytalan esetben jóváhagyást kér. Jóváhagyás előtt a „Telefonon töröltek visszahozása” visszavonja. Ha van hasonló bejegyzés a telefonon, a TickTickben nem töröl.
- Visszaírás (alapból kikapcsolva): a Rememberben kipipált feladat a TickTickben is kész lesz, az átírt cím, szöveg, határidő és `#címke` is átmegy. Bekapcsoláskor az app eldobható feladatokon kipróbálja, mit enged a TickTick, és csak azt használja. A próba eredményét megjegyzi, ezért ki- és bekapcsoláskor vagy frissítés után nem hoz létre újabb próbafeladatot. Ötnél több változásnál jóváhagyást kér.
- Új feladat: amit a Rememberben egy „TickTick: <lista>” mappába írsz, az a TickTick azonos listájába kerül. A visszaírás előtti időből ott maradt bejegyzésekhez jóváhagyást kér.
- Címkézés a telefonon: a szöveg utolsó sorába csak `#címke` szavakat írj.
- Ami nem megy vissza, az a telefonon marad: ellenőrzőlistás vagy leírásos feladat szövege, ismétlődő feladat kipipálása és határideje, emlékeztető, és az új bejegyzés a „TickTick: …” mappákon kívül.
- Ha mindkét oldal változott, a TickTické nyer, a telefonos változat másolatként megmarad.
- Háttérszinkron: alapból 30 percenként, bezárt app mellett is (15, 30, 60 perc vagy ki). A rendszer időzítője indítja a `syncberry-headless` programot, ami egy szinkron után kilép. Az időzítőt az app minden indításkor újra bejegyzi, ezért telepítés után egyszer meg kell nyitni. Ha jóváhagyásra váró változás van, értesítést küld, magától nem hagyja jóvá.
- Napló: a telefonon, az app saját mappájában (`log.txt`), a háttérszinkron is ide ír.
- „Címkepróba”: csak olvas, azt nézi meg, látszik-e egy Remember-címke a hivatalos API-n.
- Első szinkronkor törli a próba-app „Remember Sync teszt” mappáját.

Build: `.github/workflows/remembersync.yml`. A bb10-build fordít, a csomagot a BlackBerry 10.3.1-es SDK készíti, mert a bb10-build csomagolója kihagyja a háttérprogramot.

## TLS

BB10's built-in TLS stack (Qt 4.8 + system OpenSSL) fails the handshake with `api.ticktick.com`.
SyncBerry therefore makes its HTTPS calls with a bundled [Mbed TLS](https://github.com/Mbed-TLS/mbedtls)
3.6 LTS (TLS 1.2 + 1.3, Apache-2.0), see `src/TlsHttp.*`. CI checks it out into `app/3rdparty/mbedtls`.
Certificates are verified against Mozilla's root list in `assets/cacert.pem`.

## License

MIT, see [LICENSE](../LICENSE). Bundled: Mbed TLS (Apache-2.0) and the Mozilla root list (MPL-2.0).
