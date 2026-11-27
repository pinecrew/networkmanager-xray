# SPDX-FileCopyrightText: 2026 citrux
# SPDX-License-Identifier: GPL-2.0-or-later
# Parts of nm-xray-service, a library so the tests can link them.
add_library(xray-service-parts STATIC
    xray-policy.c xray-policy.h
    xray-drop.c xray-drop.h)
target_include_directories(xray-service-parts PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(xray-service-parts PUBLIC PkgConfig::DEPS)
