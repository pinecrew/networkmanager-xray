# SPDX-FileCopyrightText: 2026 citrux
# SPDX-License-Identifier: GPL-2.0-or-later
cmake_minimum_required(VERSION 3.22)
project(networkmanager-vpn-plugin-xray VERSION 0.1.1 LANGUAGES C)

option(BUILD_CORE "Build the VPN service, the libnm editor plugin and their data files" ON)
option(BUILD_PLASMA "Build the Plasma (plasma-nm) UI plugin; needs PLASMA_NM_SOURCE_DIR" ON)
if(NOT BUILD_CORE AND NOT BUILD_PLASMA)
    message(FATAL_ERROR "BUILD_CORE and BUILD_PLASMA are both OFF: nothing to build")
endif()
include(CTest) # BUILD_TESTING, ON by default

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON) # gnu11
set(CMAKE_C_VISIBILITY_PRESET hidden)
add_compile_options("$<$<COMPILE_LANGUAGE:C>:-Wall;-Wextra;-Wno-unused-parameter>")

find_package(PkgConfig REQUIRED)
pkg_check_modules(DEPS REQUIRED IMPORTED_TARGET libnm json-glib-1.0 glib-2.0 gio-unix-2.0)

# NetworkManager and D-Bus only look in their own directories, so a working
# install needs CMAKE_INSTALL_PREFIX=/usr. Distros that keep VPN services out of
# libexec (Arch) also pass -DCMAKE_INSTALL_LIBEXECDIR=lib.
include(GNUInstallDirs)
set(NM_PLUGIN_DIR "${CMAKE_INSTALL_LIBDIR}/NetworkManager" CACHE PATH "libnm VPN editor plugins and VPN/*.name")
set(DBUS_SYSTEM_POLICY_DIR "${CMAKE_INSTALL_DATADIR}/dbus-1/system.d" CACHE PATH "D-Bus system bus policy")
set(SYSUSERS_DIR "lib/sysusers.d" CACHE PATH "systemd sysusers.d")

# gettext: user-visible messages of the service, the libnm plugin and the
# shared code. po/ has the template target; there are no translations yet.
set(GETTEXT_PACKAGE "NetworkManager-xray")
add_compile_definitions(
    "$<$<COMPILE_LANGUAGE:C>:GETTEXT_PACKAGE=\"${GETTEXT_PACKAGE}\">"
    "$<$<COMPILE_LANGUAGE:C>:LOCALEDIR=\"${CMAKE_INSTALL_FULL_LOCALEDIR}\">"
    "$<$<COMPILE_LANGUAGE:C>:NM_XRAY_VERSION=\"${PROJECT_VERSION}\">")

# shared/ is used by both halves. BUILD_CORE=OFF builds only the Plasma plugin
# (and its selftest), against an installed core package.
add_subdirectory(shared)
if(BUILD_CORE)
    add_subdirectory(service)
    add_subdirectory(editor)
    add_subdirectory(data)
    add_subdirectory(po)
    if(BUILD_TESTING)
        add_subdirectory(tests)
    endif()
    install(FILES README.md DESTINATION ${CMAKE_INSTALL_DOCDIR} COMPONENT core)
    install(DIRECTORY docs/ DESTINATION ${CMAKE_INSTALL_DOCDIR} COMPONENT core)
endif()
if(BUILD_PLASMA)
    add_subdirectory(plasma)
endif()
