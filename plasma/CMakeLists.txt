# SPDX-FileCopyrightText: 2026 citrux
# SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
# plasmanetworkmanagement_xrayui.so: the plasma-nm UI plugin for the xray VPN type.
#
# plasma-nm does not install headers for its private editor library, so this
# builds against a plasma-nm source tree of the *same version* as the installed
# plasma-nm (-DPLASMA_NM_SOURCE_DIR=...) and links the installed
# libplasmanm_editor.so. Rebuild whenever plasma-nm is updated.
enable_language(CXX)

find_package(ECM 6.0 REQUIRED NO_MODULE)
list(APPEND CMAKE_MODULE_PATH ${ECM_MODULE_PATH})

# The compiler settings plasma-nm itself uses. Everything here is scoped to
# this directory, so the C targets elsewhere are not affected.
set(KDE_COMPILERSETTINGS_LEVEL "5.82")
include(KDECompilerSettings NO_POLICY_SCOPE)
include(ECMQtDeclareLoggingCategory)
add_definitions(-DQT_NO_KEYWORDS -DQT_NO_URL_CAST_FROM_STRING)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON) # ui_*.h, plasma_nm_xray.h

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)
find_package(KF6 REQUIRED COMPONENTS ColorScheme CoreAddons I18n WidgetsAddons NetworkManagerQt Service)

set(PLASMA_NM_SOURCE_DIR "" CACHE PATH "plasma-nm source tree matching the installed plasma-nm")
if(NOT EXISTS "${PLASMA_NM_SOURCE_DIR}/libs/editor/vpnuiplugin.h")
    message(FATAL_ERROR "set PLASMA_NM_SOURCE_DIR to a plasma-nm source tree, or -DBUILD_PLASMA=OFF")
endif()
find_library(PLASMANM_EDITOR_LIB plasmanm_editor REQUIRED)

# Not KDEInstallDirs: it would fight the GNUInstallDirs layout the C parts use.
# QT6_INSTALL_PLUGINS is what KDE_INSTALL_PLUGINDIR resolves to for a /usr prefix.
set(PLASMA_VPN_PLUGIN_DIR "${QT6_INSTALL_PLUGINS}/plasma/network/vpn" CACHE PATH "plasma-nm VPN UI plugins")
set(plasma_nm_includes
    ${CMAKE_CURRENT_SOURCE_DIR}/shim
    ${PLASMA_NM_SOURCE_DIR}/libs/editor
    ${PLASMA_NM_SOURCE_DIR}/libs/editor/widgets)

add_library(plasmanetworkmanagement_xrayui MODULE)
target_sources(plasmanetworkmanagement_xrayui PRIVATE
    xray.cpp
    xrayauth.cpp
    xrayconfig.cpp
    xrayconfigdialog.cpp
    xraypickerdialog.cpp
    xraywidget.cpp
    xray.h
    xrayauth.h
    xrayconfig.h
    xrayconfigdialog.h
    xraypickerdialog.h
    xraywidget.h
)
ecm_qt_declare_logging_category(plasmanetworkmanagement_xrayui
    HEADER plasma_nm_xray.h
    IDENTIFIER PLASMA_NM_XRAY_LOG
    CATEGORY_NAME org.kde.plasma.nm.xray
    DESCRIPTION "Plasma NM (xray plugin)"
    EXPORT PLASMANM_XRAY)
ki18n_wrap_ui(plasmanetworkmanagement_xrayui xraywidget.ui xrayauth.ui xrayconfigdialog.ui xraypickerdialog.ui)
target_compile_definitions(plasmanetworkmanagement_xrayui PRIVATE
    TRANSLATION_DOMAIN="plasmanetworkmanagement_xrayui")
target_include_directories(plasmanetworkmanagement_xrayui PRIVATE ${plasma_nm_includes})
target_link_libraries(plasmanetworkmanagement_xrayui PRIVATE
    xray-common
    ${PLASMANM_EDITOR_LIB}
    Qt6::Widgets
    KF6::ColorScheme
    KF6::CoreAddons
    KF6::I18n
    KF6::WidgetsAddons
    KF6::NetworkManagerQt
    KF6::Service)
# Same directory layout as the install, so the selftest can load it from the build tree.
set_target_properties(plasmanetworkmanagement_xrayui PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/plugins/plasma/network/vpn)
install(TARGETS plasmanetworkmanagement_xrayui DESTINATION ${PLASMA_VPN_PLUGIN_DIR} COMPONENT plasma)

if(BUILD_TESTING)
    # Loads the plugin the way plasma-nm does, without a display.
    add_executable(xray-plasma-selftest selftest.cpp)
    target_include_directories(xray-plasma-selftest PRIVATE ${plasma_nm_includes})
    target_link_libraries(xray-plasma-selftest PRIVATE
        ${PLASMANM_EDITOR_LIB} Qt6::Widgets KF6::CoreAddons KF6::WidgetsAddons KF6::NetworkManagerQt PkgConfig::DEPS)

    set(selftest_link "vless://b8c3a3a2-1f0e-4f43-9d55-2b5f0f3f0e11@203.0.113.7:443?security=tls&sni=a.example#selftest")
    file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/selftest.vless "${selftest_link}\n")
    add_test(NAME plasma-selftest
             COMMAND xray-plasma-selftest "${selftest_link}" ${CMAKE_CURRENT_BINARY_DIR}/selftest.vless)
    set_tests_properties(plasma-selftest PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins")
endif()
