# Conventions for AI-generated changes (SyncBerry, BB10 native app)

- The app lives in `app/` (Cascades, Qt 4.8, BB10 SDK 10.3). Ignore `spike/` unless the issue names it.
- Compiler: Clang in the BB10 toolchain, C++11 language, but NO exceptions, NO RTTI, Dinkumware C++03 library (no <array>, <memory> smart pointers etc.). Prefer Qt types (QString, QList, QMap).
- Qt 4 headers: network classes need the module prefix, e.g. `#include <QtNetwork/QNetworkReply>`.
- JSON: `bb::data::JsonDataAccess` (lib bbdata). Remember database: `bb::pim::notebook::NotebookService` (lib bbpim).
- Every new .cpp must be added to `app/CMakeLists.txt`; every new QObject header to `qt4_wrap_cpp`.
- QML files only in `app/assets/`, loaded with `asset:///`.
- UI text is Hungarian. Source files are UTF-8 (main.cpp sets the UTF-8 codec for C strings).
- Keep changes small and limited to the issue. Do not touch `.github/` unless asked.
