# SPDX-FileCopyrightText: 2026 citrux
# SPDX-License-Identifier: GPL-2.0-or-later
# nm-xray-service: the D-Bus service NetworkManager starts; runs xray.
# Policy checks and the privilege drop are a library so the tests can link them.
add_library(xray-service-parts STATIC
    xray-policy.c xray-policy.h
    xray-drop.c xray-drop.h)
target_include_directories(xray-service-parts PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(xray-service-parts PUBLIC PkgConfig::DEPS)

add_executable(nm-xray-service nm-xray-service.c)
target_link_libraries(nm-xray-service PRIVATE xray-service-parts xray-common)
install(TARGETS nm-xray-service DESTINATION ${CMAKE_INSTALL_LIBEXECDIR} COMPONENT core)
