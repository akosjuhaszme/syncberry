# SPDX-License-Identifier: MIT
# SyncBerry (TickTick, Notion and iCloud with BB10 Remember). Built in CI with ghcr.io/xiazy/blackberry10-toolchain (bb10-build).
cmake_minimum_required(VERSION 3.20)
project(syncberry LANGUAGES C CXX)
set(CMAKE_C_STANDARD 99)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/arm/o.le-v7-g")
include(BB10Qt4)

# Mbed TLS (Apache-2.0), checked out by CI into 3rdparty/mbedtls (pinned tag).
# BB10's system TLS cannot talk to many current servers; this gives TLS 1.2 + 1.3.
set(MBEDTLS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/mbedtls")
if(NOT EXISTS "${MBEDTLS_DIR}/library/ssl_tls.c")
    message(FATAL_ERROR "Mbed TLS missing: clone Mbed-TLS/mbedtls v3.6.8 into app/3rdparty/mbedtls")
endif()
file(GLOB MBEDTLS_SOURCES "${MBEDTLS_DIR}/library/*.c")
add_library(mbedtls_bundled STATIC ${MBEDTLS_SOURCES})
target_include_directories(mbedtls_bundled PUBLIC "${MBEDTLS_DIR}/include" PRIVATE "${MBEDTLS_DIR}/library")

# Shared by the app and its background program.
qt4_wrap_cpp(CORE_MOC src/SyncController.h)
add_library(synccore STATIC src/SyncController.cpp src/RememberStore.cpp src/RememberExport.cpp src/TickTickParse.cpp src/TickTickWrite.cpp src/NotionParse.cpp src/NotionEdit.cpp src/NotionFetch.cpp src/NotionStore.cpp src/IcloudCrypto.cpp src/IcloudParse.cpp src/IcloudClient.cpp src/IcloudStore.cpp src/NoteInbox.cpp src/SyncChoice.cpp src/TlsHttp.cpp src/HttpParse.cpp src/SyncLock.cpp ${CORE_MOC})
target_include_directories(synccore PUBLIC src)
target_link_libraries(synccore PUBLIC mbedtls_bundled z)

qt4_wrap_cpp(APP_MOC src/BackgroundTimer.h src/KeySharing.h src/Feedback.h)
add_executable(syncberry src/main.cpp src/BackgroundTimer.cpp src/KeySharing.cpp src/Feedback.cpp src/LogScrub.cpp ${APP_MOC})
target_link_libraries(syncberry PRIVATE synccore
    bbcascades bbpim bbdevice bbplatform bbsystem bbdata bb QtDeclarative QtScript QtSvg QtSql QtXmlPatterns QtGui QtNetwork socket QtCore)

qt4_wrap_cpp(HEADLESS_MOC src/HeadlessRunner.h)
add_executable(syncberry-headless src/headless.cpp src/HeadlessRunner.cpp ${HEADLESS_MOC})
target_link_libraries(syncberry-headless PRIVATE synccore
    bbpim bbsystem bbdata bbplatform bb QtDeclarative QtScript QtSvg QtSql QtXmlPatterns QtGui QtNetwork socket QtCore)
