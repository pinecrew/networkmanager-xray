# SPDX-FileCopyrightText: 2026 citrux
# SPDX-License-Identifier: GPL-2.0-or-later
# libnm-vpn-plugin-xray.so: the NMVpnEditorPlugin libnm loads for nmcli and
# other libnm clients (connection import). Only the factory is exported.
add_library(nm-vpn-plugin-xray MODULE nm-xray-editor-plugin.c)
set_target_properties(nm-vpn-plugin-xray PROPERTIES PREFIX "" OUTPUT_NAME libnm-vpn-plugin-xray)
target_link_libraries(nm-vpn-plugin-xray PRIVATE xray-common)
target_link_options(nm-vpn-plugin-xray PRIVATE -Wl,--no-undefined)
install(TARGETS nm-vpn-plugin-xray DESTINATION ${NM_PLUGIN_DIR} COMPONENT core)
