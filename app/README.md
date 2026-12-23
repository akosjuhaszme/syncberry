# SyncBerry (v0.2)

TickTick → BlackBerry 10 Remember, natív Cascades app. Visszafelé egyelőre a kipipálás megy.

- Belépés: TickTick személyes API token (web: Beállítások > Fiók > API Token), az app a telefonon tárolja.
- Feladatlisták → saját Remember mappák („TickTick: <lista>”), NOTE típusú listák és a feladatlistákban lévő egyes jegyzetek (task `kind` = `NOTE`) → gyári „Unfiled Entries - Notes” mappa. A korábban feladatként áthozott jegyzeteket a következő szinkron áthelyezi.
- Címkék → `#címke` sor a bejegyzés szövegének végén (a BB10 notebook API-ban nincs címkekezelés).
- A TickTickben kész/törölt feladatok a Remember-ben késznek jelölődnek.
- Visszaírás (alapból kikapcsolva): a Rememberben kipipált feladat a TickTickben is kész lesz. Bekapcsoláskor az app egy eldobható feladaton kipróbálja az írást. Ismétlődő feladatot nem küld, ötnél több kipipálásnál jóváhagyást kér.
- A telefonon átírt bejegyzést nem írja felül, a telefonon töröltet nem hozza vissza (ezeket még nem küldi el). Ha mindkét oldal változott, a TickTické nyer, a telefonos változat másolatként megmarad.
- „Címkepróba”: csak olvas, azt nézi meg, látszik-e egy Remember-címke a hivatalos API-n.
- Első szinkronkor törli a próba-app „Remember Sync teszt” mappáját.

Build: `.github/workflows/remembersync.yml` (bb10-build, Device-CMake).

## TLS

BB10's built-in TLS stack (Qt 4.8 + system OpenSSL) fails the handshake with `api.ticktick.com`.
SyncBerry therefore makes its HTTPS calls with a bundled [Mbed TLS](https://github.com/Mbed-TLS/mbedtls)
3.6 LTS (TLS 1.2 + 1.3, Apache-2.0), see `src/TlsHttp.*`. CI checks it out into `app/3rdparty/mbedtls`.
Certificates are verified against Mozilla's root list in `assets/cacert.pem`.
