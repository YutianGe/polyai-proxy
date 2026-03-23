cmake_minimum_required(VERSION 3.16)

project(claude-proxy VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Qt auto tools
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Core Network Widgets)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Core Network Widgets)

# MSVC UTF-8 source encoding + permissive mode for Qt5 OSGeo4W headers
# (Qt5's qhashfunctions.h uses reinterpret_cast<quintptr>(int) which MSVC 2019 rejects without /permissive)
if(MSVC)
    add_compile_options(/utf-8)
endif()

# Third-party httpserver library
add_subdirectory(third_party/httpserver)

# Main executable
add_executable(claude-proxy WIN32
    src/main.cpp
    src/mainwindow.cpp
    src/mainwindow.h
    src/abstractproviderhandler.cpp
    src/abstractproviderhandler.h
    src/anthropichandler.cpp
    src/anthropichandler.h
    src/geminihandler.cpp
    src/geminihandler.h
    src/bedrockhandler.cpp
    src/bedrockhandler.h
    src/azurehandler.cpp
    src/azurehandler.h
    src/claudeproxyhandler.cpp
    src/claudeproxyhandler.h
)

target_link_libraries(claude-proxy PRIVATE
    httpserver
    Qt${QT_VERSION_MAJOR}::Core
    Qt${QT_VERSION_MAJOR}::Network
    Qt${QT_VERSION_MAJOR}::Widgets
)

# Copy config.ini to build output directory
configure_file(
    ${CMAKE_SOURCE_DIR}/config/config.ini
    ${CMAKE_BINARY_DIR}/config.ini
    COPYONLY
)
