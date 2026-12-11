# SPDX-License-Identifier: MIT
# Remember Sync (TickTick -> BB10 Remember). Built in CI with ghcr.io/xiazy/blackberry10-toolchain (bb10-build).
cmake_minimum_required(VERSION 3.20)
project(remembersync LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/arm/o.le-v7-g")
include(BB10Qt4)
qt4_wrap_cpp(MOC_SOURCES src/SyncController.h)
add_executable(remembersync src/main.cpp src/SyncController.cpp src/RememberStore.cpp src/TickTickParse.cpp ${MOC_SOURCES})
target_include_directories(remembersync PRIVATE src)
target_link_libraries(remembersync PRIVATE
    bbcascades bbpim bbsystem bbdata bb QtDeclarative QtScript QtSvg QtSql QtXmlPatterns QtGui QtNetwork socket QtCore)
