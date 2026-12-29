find_package(Python3 REQUIRED COMPONENTS Interpreter)

function(add_golden_test name)
    add_test(
        NAME ${name}
        COMMAND
            ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/run_golden.py
            --compiler $<TARGET_FILE:klepc>
            --input ${CMAKE_CURRENT_SOURCE_DIR}/golden/${name}.klep
            --expected ${CMAKE_CURRENT_SOURCE_DIR}/golden/${name}.expected
    )
endfunction()

file(GLOB_RECURSE GOLDEN_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/golden/*.klep")
list(FILTER GOLDEN_TESTS EXCLUDE REGEX "/deps/")
list(FILTER GOLDEN_TESTS EXCLUDE REGEX "/multifile/")
foreach(test_file IN LISTS GOLDEN_TESTS)
    file(RELATIVE_PATH rel_path "${CMAKE_CURRENT_SOURCE_DIR}/golden" "${test_file}")
    string(REGEX REPLACE "\\.klep$" "" test_name "${rel_path}")
    add_golden_test(${test_name})
endforeach()

file(GLOB MULTIFILE_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/golden/multifile/*/main.klep")
foreach(test_file IN LISTS MULTIFILE_TESTS)
    file(RELATIVE_PATH rel_path "${CMAKE_CURRENT_SOURCE_DIR}/golden" "${test_file}")
    string(REGEX REPLACE "/main\\.klep$" "" test_name "${rel_path}")
    add_test(
        NAME ${test_name}
        COMMAND
            ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/run_golden.py
            --compiler $<TARGET_FILE:klepc>
            --input ${CMAKE_CURRENT_SOURCE_DIR}/golden/${test_name}/main.klep
            --expected ${CMAKE_CURRENT_SOURCE_DIR}/golden/${test_name}/main.expected
    )
endforeach()

if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|x86_64)$")
    add_test(
        NAME win64/stack_float_simd
        COMMAND
            ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/test_win64_stack_float.py
            --compiler $<TARGET_FILE:klepc>
            --input ${CMAKE_CURRENT_SOURCE_DIR}/win64/stack_float_simd.klep
    )
endif()
