cmake_minimum_required(VERSION 3.16)
project(convert LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

if(WIN32)
    enable_language(RC)
    set(app_icon_resource_windows "${CMAKE_CURRENT_SOURCE_DIR}/resources.rc")
else()
    set(app_icon_resource_windows "")
endif()

# Qt6, если есть; иначе Qt5 — поддержка обеих версий одним файлом
find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Core Widgets)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Core Widgets)

add_executable(convert
    main.cpp
    mainwindow.cpp
    mainwindow.h
    ${app_icon_resource_windows}
)
if(WIN32)
    set_target_properties(convert PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

target_link_libraries(convert
    PRIVATE
        Qt${QT_VERSION_MAJOR}::Core
        Qt${QT_VERSION_MAJOR}::Widgets
)

include(GNUInstallDirs)
install(TARGETS convert
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
