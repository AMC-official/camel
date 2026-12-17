cmake_minimum_required(VERSION 3.16)
project(Camel VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network Svg Concurrent)

# One platform backend is compiled and linked per operating system. Common
# code sees only systemmonitor.h.
if(WIN32)
    set(CAMEL_PLATFORM_SOURCES systemmonitor_windows.cpp)
    set(CAMEL_PLATFORM_LIBS pdh dxgi dxguid psapi)
elseif(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
    set(CAMEL_PLATFORM_SOURCES systemmonitor_freebsd.cpp)
    set(CAMEL_PLATFORM_LIBS "")
else()
    set(CAMEL_PLATFORM_SOURCES systemmonitor_linux.cpp)
    set(CAMEL_PLATFORM_LIBS ${CMAKE_DL_LIBS})
endif()

set(CAMEL_COMMON_SOURCES
    mainwindow.h
    mainwindow.cpp
    apiclient.h
    apiclient.cpp
    widgets.h
    widgets.cpp
    alpacaeditor.h
    alpacaeditor.cpp
    modelexplorer.h
    modelexplorer.cpp
    monitorpage.h
    monitorpage.cpp
    systemmonitor.h
    systemmonitor.cpp
    ${CAMEL_PLATFORM_SOURCES}
    resources.qrc
)

add_executable(camel main.cpp ${CAMEL_COMMON_SOURCES})
target_link_libraries(camel PRIVATE Qt6::Widgets Qt6::Network Qt6::Svg Qt6::Concurrent ${CAMEL_PLATFORM_LIBS})

option(CAMEL_BUILD_TEST "Build the headless UI test driver" OFF)
if(CAMEL_BUILD_TEST)
    add_executable(camel_uitest uitest.cpp ${CAMEL_COMMON_SOURCES})
    target_link_libraries(camel_uitest PRIVATE Qt6::Widgets Qt6::Network Qt6::Svg Qt6::Concurrent ${CAMEL_PLATFORM_LIBS})
endif()

include(GNUInstallDirs)
install(TARGETS camel RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
