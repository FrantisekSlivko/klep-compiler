find_package(Python3 REQUIRED COMPONENTS Interpreter)

function(add_golden_test name)
    add_test(
        NAME ${name}
        COMMAND
            ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/run_golden.py
            --compiler $<TARGET_FILE:main>
            --input ${CMAKE_CURRENT_SOURCE_DIR}/golden/${name}.klep
            --expected ${CMAKE_CURRENT_SOURCE_DIR}/golden/${name}.expected
    )
endfunction()

file(GLOB_RECURSE GOLDEN_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/golden/*.klep")
list(FILTER GOLDEN_TESTS EXCLUDE REGEX "/deps/")
foreach(test_file IN LISTS GOLDEN_TESTS)
    file(RELATIVE_PATH rel_path "${CMAKE_CURRENT_SOURCE_DIR}/golden" "${test_file}")
    string(REGEX REPLACE "\\.klep$" "" test_name "${rel_path}")
    add_golden_test(${test_name})
endforeach()
