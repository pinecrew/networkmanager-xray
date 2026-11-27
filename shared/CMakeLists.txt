# SPDX-FileCopyrightText: 2026 citrux
# SPDX-License-Identifier: GPL-2.0-or-later
# Code without privileges, used by the service, the editor plugin, the Plasma
# plugin and the tests: share-link and JSON import, split-tunnel parsing,
# geodata list names.
add_library(xray-common STATIC
    xray-uri.c xray-uri.h
    xray-import.c xray-import.h
    xray-split.c xray-split.h
    xray-geodata.c xray-geodata.h)
set_target_properties(xray-common PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(xray-common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(xray-common PUBLIC PkgConfig::DEPS)
