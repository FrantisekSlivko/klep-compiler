find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_test(
    NAME cli
    COMMAND
        ${Python3_EXECUTABLE} -m unittest discover
        -s ${CMAKE_CURRENT_SOURCE_DIR}
        -p "test_*.py"
        -v
)

set_tests_properties(cli PROPERTIES
    ENVIRONMENT "KLEP_CLI=${CLI_EXECUTABLE};KLEP_COMPILER=${KLEPC_EXECUTABLE}"
)
