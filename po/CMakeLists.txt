# SPDX-FileCopyrightText: 2026 citrux
# SPDX-License-Identifier: GPL-2.0-or-later
# `cmake --build . --target pot` writes po/NetworkManager-xray.pot.
# Translations listed in LINGUAS (<lang>.po) are compiled and installed.
find_program(XGETTEXT xgettext)
find_program(MSGFMT msgfmt)

if(XGETTEXT)
    file(STRINGS POTFILES.in potfiles REGEX "^[^#]")
    add_custom_target(pot
        COMMAND ${XGETTEXT} --from-code=UTF-8 --keyword=_ --keyword=N_ --add-comments
                --package-name=${PROJECT_NAME} --package-version=${PROJECT_VERSION}
                -o ${CMAKE_CURRENT_SOURCE_DIR}/${GETTEXT_PACKAGE}.pot ${potfiles}
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
        COMMENT "Extracting translatable strings")
endif()

file(STRINGS LINGUAS linguas REGEX "^[^#]")
if(linguas AND NOT MSGFMT)
    message(FATAL_ERROR "msgfmt is needed to build the translations in po/LINGUAS")
endif()
foreach(lang ${linguas})
    set(mo ${CMAKE_CURRENT_BINARY_DIR}/${lang}.mo)
    add_custom_command(OUTPUT ${mo}
        COMMAND ${MSGFMT} -o ${mo} ${CMAKE_CURRENT_SOURCE_DIR}/${lang}.po
        DEPENDS ${lang}.po)
    list(APPEND mo_files ${mo})
    install(FILES ${mo} DESTINATION ${CMAKE_INSTALL_LOCALEDIR}/${lang}/LC_MESSAGES
            RENAME ${GETTEXT_PACKAGE}.mo COMPONENT core)
endforeach()
if(mo_files)
    add_custom_target(translations ALL DEPENDS ${mo_files})
endif()
