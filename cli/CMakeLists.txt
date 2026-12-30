cmake_minimum_required(VERSION 3.16)
project(klep_cli C)

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/deps/tomlc17/src/tomlc17.c")
  message(FATAL_ERROR "Missing deps/tomlc17/src/tomlc17.c. Run: git submodule update --init --recursive")
endif()

add_library(tomlc17 OBJECT
  deps/tomlc17/src/tomlc17.c
  src/toml_shim.c
)

set_target_properties(tomlc17 PROPERTIES
  C_STANDARD 17
  C_STANDARD_REQUIRED ON
  C_EXTENSIONS OFF
)

target_include_directories(tomlc17 PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/deps/tomlc17/src"
)

find_program(KLEPC_EXECUTABLE
  NAMES klepc
  PATHS
    "${CMAKE_CURRENT_SOURCE_DIR}/../bin"
    "${CMAKE_CURRENT_SOURCE_DIR}/../cmake-build-release"
    "${CMAKE_CURRENT_SOURCE_DIR}/../cmake-build-debug"
  NO_DEFAULT_PATH
)
if(NOT KLEPC_EXECUTABLE)
  find_program(KLEPC_EXECUTABLE NAMES klepc REQUIRED)
endif()

set(CLI_OUTPUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../bin")
set(CLI_EXECUTABLE "${CLI_OUTPUT_DIR}/klep${CMAKE_EXECUTABLE_SUFFIX}")

add_custom_command(
  OUTPUT "${CLI_EXECUTABLE}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${CLI_OUTPUT_DIR}"
  COMMAND "${KLEPC_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/main.klep"
    -o "${CLI_EXECUTABLE}"
    --ld-args "-x none $<JOIN:$<TARGET_OBJECTS:tomlc17>, >"
  DEPENDS
    tomlc17
    $<TARGET_OBJECTS:tomlc17>
    "${CMAKE_CURRENT_SOURCE_DIR}/src/main.klep"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/args.klep"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/project.klep"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/build.klep"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/toolchain.klep"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/toml.klep"
  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
  COMMENT "Compiling Klep CLI executable with klepc"
  VERBATIM
)

add_custom_target(cli_app ALL DEPENDS "${CLI_EXECUTABLE}")

include(CTest)
if(BUILD_TESTING)
  add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../tests/cli ${CMAKE_CURRENT_BINARY_DIR}/tests)
endif()
