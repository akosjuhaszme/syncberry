# Remember Sync (v0.1)

TickTick → BlackBerry 10 Remember, egyirányú szinkron. Natív Cascades app.

- Belépés: TickTick személyes API token (web: Beállítások > Fiók > API Token), az app a telefonon tárolja.
- Feladatlisták → saját Remember mappák („TickTick: <lista>”), NOTE típusú listák → gyári „Unfiled Entries - Notes” mappa.
- A TickTickben kész/törölt feladatok a Remember-ben késznek jelölődnek.
- Első szinkronkor törli a próba-app „Remember Sync teszt” mappáját.

Build: `.github/workflows/remembersync.yml` (bb10-build, Device-CMake).
