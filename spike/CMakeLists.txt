# SPDX-License-Identifier: MIT
# Notebook API spike: built in CI with ghcr.io/xiazy/blackberry10-toolchain (bb10-build).
cmake_minimum_required(VERSION 3.20)
project(remembertest LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/arm/o.le-v7-g")
include(BB10Qt4)
qt4_wrap_cpp(MOC_SOURCES src/NotebookTester.h)
add_executable(remembertest src/main.cpp src/NotebookTester.cpp ${MOC_SOURCES})
target_include_directories(remembertest PRIVATE src)
target_link_libraries(remembertest PRIVATE
    bbcascades bbpim bbsystem bb QtDeclarative QtScript QtSvg QtSql QtXmlPatterns QtGui QtNetwork socket QtCore)
