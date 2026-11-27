# SPDX-FileCopyrightText: 2026 citrux
# SPDX-License-Identifier: GPL-2.0-or-later
# supports-safe-private-file-access: private connections (connection.permissions)
# are editable without admin rights. The service then refuses settings that
# name files or programs for root, and Xray always runs as the unprivileged
# nm-xray user. See docs/security.md.
set(LIBEXECDIR ${CMAKE_INSTALL_FULL_LIBEXECDIR})
if(IS_ABSOLUTE "${NM_PLUGIN_DIR}")
    set(PLUGINDIR "${NM_PLUGIN_DIR}")
else()
    set(PLUGINDIR "${CMAKE_INSTALL_PREFIX}/${NM_PLUGIN_DIR}")
endif()
configure_file(nm-xray-service.name.in nm-xray-service.name @ONLY)

install(FILES ${CMAKE_CURRENT_BINARY_DIR}/nm-xray-service.name DESTINATION ${NM_PLUGIN_DIR}/VPN COMPONENT core)
install(FILES nm-xray-service.conf DESTINATION ${DBUS_SYSTEM_POLICY_DIR} COMPONENT core)
install(FILES nm-xray.sysusers DESTINATION ${SYSUSERS_DIR} RENAME nm-xray.conf COMPONENT core)
