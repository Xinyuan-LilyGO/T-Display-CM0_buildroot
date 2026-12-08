if(NOT DEFINED ENV{DBUS_SESSION_BUS_ADDRESS} OR NOT DEFINED TEST_EXE)
    message(FATAL_ERROR "This test must be started inside dbus-run-session")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -E env
    "DBUS_SYSTEM_BUS_ADDRESS=$ENV{DBUS_SESSION_BUS_ADDRESS}"
    "BLUETOOTH_INTERFACE=hci0" "BLE_TEST_PRIVATE_BUS=1"
    "${TEST_EXE}" RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "BLE backend test failed: ${result}")
endif()
