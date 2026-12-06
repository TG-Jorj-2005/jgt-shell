add_executable(jgt_dbus_power_test power.cpp)
target_link_libraries(jgt_dbus_power_test PRIVATE jgt_services jgt_platform_os)
jgt_set_warnings(jgt_dbus_power_test)
jgt_enable_sanitizers(jgt_dbus_power_test)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_program(JGT_DBUS_RUN_SESSION dbus-run-session)
if(JGT_DBUS_RUN_SESSION)
    add_test(NAME dbus_power COMMAND "${CMAKE_COMMAND}" -E env
        --unset=DBUS_SESSION_BUS_ADDRESS --unset=DBUS_SYSTEM_BUS_ADDRESS
        --unset=DBUS_STARTER_ADDRESS --unset=DBUS_STARTER_BUS_TYPE
        "${JGT_DBUS_RUN_SESSION}" -- "${Python3_EXECUTABLE}" -E -B
        "${CMAKE_CURRENT_SOURCE_DIR}/mock_power.py" $<TARGET_FILE:jgt_dbus_power_test>)
else()
    add_test(NAME dbus_power COMMAND "${CMAKE_COMMAND}" -E echo
        "SKIP: dbus-run-session is unavailable")
    set_tests_properties(dbus_power PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP:")
endif()
set_tests_properties(dbus_power PROPERTIES LABELS "integration;dbus" SKIP_RETURN_CODE 77 TIMEOUT 25)

add_executable(jgt_dbus_tray_test tray.cpp)
target_link_libraries(jgt_dbus_tray_test PRIVATE jgt_services jgt_platform_os)
jgt_set_warnings(jgt_dbus_tray_test)
jgt_enable_sanitizers(jgt_dbus_tray_test)
if(JGT_DBUS_RUN_SESSION)
    add_test(NAME dbus_tray COMMAND "${CMAKE_COMMAND}" -E env
        --unset=DBUS_SESSION_BUS_ADDRESS --unset=DBUS_SYSTEM_BUS_ADDRESS
        --unset=DBUS_STARTER_ADDRESS --unset=DBUS_STARTER_BUS_TYPE
        "${JGT_DBUS_RUN_SESSION}" -- "${Python3_EXECUTABLE}" -E -B
        "${CMAKE_CURRENT_SOURCE_DIR}/mock_tray.py" $<TARGET_FILE:jgt_dbus_tray_test>)
else()
    add_test(NAME dbus_tray COMMAND "${CMAKE_COMMAND}" -E echo
        "SKIP: dbus-run-session is unavailable")
    set_tests_properties(dbus_tray PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP:")
endif()
set_tests_properties(dbus_tray PROPERTIES LABELS "integration;dbus" SKIP_RETURN_CODE 77 TIMEOUT 25)
add_executable(jgt_dbus_mpris_test mpris.cpp)
target_link_libraries(jgt_dbus_mpris_test PRIVATE jgt_services jgt_platform_os)
jgt_set_warnings(jgt_dbus_mpris_test)
jgt_enable_sanitizers(jgt_dbus_mpris_test)
if(JGT_DBUS_RUN_SESSION)
    add_test(NAME dbus_mpris COMMAND "${CMAKE_COMMAND}" -E env
        --unset=DBUS_SESSION_BUS_ADDRESS --unset=DBUS_SYSTEM_BUS_ADDRESS
        --unset=DBUS_STARTER_ADDRESS --unset=DBUS_STARTER_BUS_TYPE
        "${JGT_DBUS_RUN_SESSION}" -- "${Python3_EXECUTABLE}" -E -B
        "${CMAKE_CURRENT_SOURCE_DIR}/mock_mpris.py" $<TARGET_FILE:jgt_dbus_mpris_test>)
else()
    add_test(NAME dbus_mpris COMMAND "${CMAKE_COMMAND}" -E echo
        "SKIP: dbus-run-session is unavailable")
    set_tests_properties(dbus_mpris PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP:")
endif()
set_tests_properties(dbus_mpris PROPERTIES LABELS "integration;dbus" SKIP_RETURN_CODE 77 TIMEOUT 25)
add_executable(jgt_dbus_notifications_test notifications.cpp)
target_link_libraries(jgt_dbus_notifications_test PRIVATE jgt_services jgt_platform_os)
jgt_set_warnings(jgt_dbus_notifications_test)
jgt_enable_sanitizers(jgt_dbus_notifications_test)

foreach(scenario IN ITEMS server incumbent bridge)
    if(JGT_DBUS_RUN_SESSION)
        add_test(NAME "dbus_notifications_${scenario}" COMMAND "${CMAKE_COMMAND}" -E env
            --unset=DBUS_SESSION_BUS_ADDRESS --unset=DBUS_SYSTEM_BUS_ADDRESS
            --unset=DBUS_STARTER_ADDRESS --unset=DBUS_STARTER_BUS_TYPE
            "${JGT_DBUS_RUN_SESSION}" -- "${Python3_EXECUTABLE}" -E -B
            "${CMAKE_CURRENT_SOURCE_DIR}/mock_notifications.py"
            $<TARGET_FILE:jgt_dbus_notifications_test> "${scenario}")
    else()
        add_test(NAME "dbus_notifications_${scenario}" COMMAND "${CMAKE_COMMAND}" -E echo
            "SKIP: dbus-run-session is unavailable")
        set_tests_properties("dbus_notifications_${scenario}" PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP:")
    endif()
    set_tests_properties("dbus_notifications_${scenario}" PROPERTIES
        LABELS "integration;dbus" SKIP_RETURN_CODE 77 TIMEOUT 20)
endforeach()

add_executable(jgt_dbus_network_bluetooth_test service_lifecycle.cpp)
target_link_libraries(jgt_dbus_network_bluetooth_test PRIVATE jgt_services jgt_platform_os)
jgt_set_warnings(jgt_dbus_network_bluetooth_test)
jgt_enable_sanitizers(jgt_dbus_network_bluetooth_test)
foreach(service IN ITEMS network bluez)
    if(JGT_DBUS_RUN_SESSION)
        add_test(NAME "dbus_${service}" COMMAND "${CMAKE_COMMAND}" -E env
            --unset=DBUS_SESSION_BUS_ADDRESS --unset=DBUS_SYSTEM_BUS_ADDRESS
            --unset=DBUS_STARTER_ADDRESS --unset=DBUS_STARTER_BUS_TYPE
            "${JGT_DBUS_RUN_SESSION}" -- "${Python3_EXECUTABLE}" -E -B
            "${CMAKE_CURRENT_SOURCE_DIR}/mock_${service}.py" $<TARGET_FILE:jgt_dbus_network_bluetooth_test>)
    else()
        add_test(NAME "dbus_${service}" COMMAND "${CMAKE_COMMAND}" -E echo
            "SKIP: dbus-run-session is unavailable")
        set_tests_properties("dbus_${service}" PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP:")
    endif()
    set_tests_properties("dbus_${service}" PROPERTIES LABELS "integration;dbus" SKIP_RETURN_CODE 77 TIMEOUT 25)
endforeach()
