# SPDX-FileCopyrightText: 2026 citrux
# SPDX-License-Identifier: GPL-2.0-or-later
# Unit tests: no network, no xray, no root.
foreach(t split geodata)
    add_executable(test-${t} unit/test-${t}.c)
    target_link_libraries(test-${t} PRIVATE xray-common)
    add_test(NAME unit-${t} COMMAND test-${t})
endforeach()
add_executable(test-policy unit/test-policy.c)
target_link_libraries(test-policy PRIVATE xray-service-parts)
add_test(NAME unit-policy COMMAND test-policy)

# Integration tests: run real xray on generated configs. They exit 77 (skipped)
# when xray or python3 is missing.
add_executable(test-uri integration/test-uri.c)
target_link_libraries(test-uri PRIVATE xray-common)

set(integration_env
    "TEST_URI=$<TARGET_FILE:test-uri>")
foreach(t uri)
    add_test(NAME integration-${t} COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/integration/${t}.sh)
    set_tests_properties(integration-${t} PROPERTIES ENVIRONMENT "${integration_env}" SKIP_RETURN_CODE 77)
endforeach()
