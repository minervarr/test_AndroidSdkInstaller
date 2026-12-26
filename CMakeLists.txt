# test_AndroidSdkInstaller: tests of the C++ core (src_AndroidSdkInstaller) and the developer front ends.
#
# Unit tests, conformance tests (C++ core vs the Python reference in reference_python/, both run on OFFLINE fixtures)
# and a download conformance test against a 127.0.0.1 server. Nothing touches the real network or a real SDK.
#
#   cmake -S test_AndroidSdkInstaller -B build && cmake --build build -j4 && ctest --test-dir build --output-on-failure
cmake_minimum_required(VERSION 3.22)
project(sdkinstaller_tests VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(SNI_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src_AndroidSdkInstaller" CACHE PATH
    "Path of the essential repository (src_AndroidSdkInstaller)")
set(SNI_DOC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../doc_AndroidSdkInstaller" CACHE PATH
    "Path of the documentation repository (doc_AndroidSdkInstaller)")
get_filename_component(SNI_SRC_DIR "${SNI_SRC_DIR}" ABSOLUTE BASE_DIR "${CMAKE_BINARY_DIR}")
get_filename_component(SNI_DOC_DIR "${SNI_DOC_DIR}" ABSOLUTE BASE_DIR "${CMAKE_BINARY_DIR}")
if(NOT EXISTS "${SNI_SRC_DIR}/CMakeLists.txt")
  message(FATAL_ERROR
    "test_AndroidSdkInstaller: src_AndroidSdkInstaller was not found at '${SNI_SRC_DIR}'.\n"
    "Place it next to test_AndroidSdkInstaller, or pass -DSNI_SRC_DIR=/path/to/src_AndroidSdkInstaller.")
endif()

add_subdirectory("${SNI_SRC_DIR}" android_sdk_src)
enable_testing()

set(SNI_TMP "${CMAKE_CURRENT_BINARY_DIR}/scratch")
file(MAKE_DIRECTORY "${SNI_TMP}")
set(SNI_FIXTURES "${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
set(SNI_REF "${CMAKE_CURRENT_SOURCE_DIR}/reference_python")
set(SNI_TOOLS "${CMAKE_CURRENT_SOURCE_DIR}/tools")

add_executable(unit_tests tests/unit_tests.cc)
target_link_libraries(unit_tests PRIVATE android_sdk_core)
target_compile_definitions(unit_tests PRIVATE SDK_TEST_TMP="${SNI_TMP}" SDK_FIXTURES="${SNI_FIXTURES}")
target_compile_options(unit_tests PRIVATE -Wall -Wextra)
add_test(NAME unit_tests COMMAND unit_tests)

add_executable(probe tests/probe.cc)
target_link_libraries(probe PRIVATE android_sdk_core)
target_compile_options(probe PRIVATE -Wall -Wextra)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  set(SNI_PY "${Python3_EXECUTABLE}")
else()
  set(SNI_PY "")
  message(STATUS "test_AndroidSdkInstaller: python3 not found, conformance and front-end tests are skipped")
endif()

add_executable(conformance_tests tests/conformance_tests.cc)
target_link_libraries(conformance_tests PRIVATE android_sdk_core)
target_compile_definitions(conformance_tests PRIVATE
  SDK_PROBE="$<TARGET_FILE:probe>" SDK_PYTHON="${SNI_PY}" SDK_ORACLE="${CMAKE_CURRENT_SOURCE_DIR}/tests/oracle_probe.py"
  SDK_REFERENCE_DIR="${SNI_REF}" SDK_FIXTURES="${SNI_FIXTURES}" SDK_TEST_TMP="${SNI_TMP}")
target_compile_options(conformance_tests PRIVATE -Wall -Wextra)
add_dependencies(conformance_tests probe)
foreach(name conformance_human conformance_sort_key conformance_manifest_archives_for_each_cpu
             conformance_family_and_resolve conformance_plan conformance_sha1_and_env
             conformance_java_detection conformance_install conformance_fetch_manifest_cache)
  add_test(NAME ${name} COMMAND conformance_tests ${name})
  set_tests_properties(${name} PROPERTIES TIMEOUT 300 RUN_SERIAL ON)
endforeach()

if(Python3_FOUND)
  find_package(CURL QUIET)
  if(CURL_FOUND)
    add_test(NAME conformance_download_localhost
             COMMAND ${Python3_EXECUTABLE} -B -I ${CMAKE_CURRENT_SOURCE_DIR}/tests/download_conformance.py
                     "${SNI_REF}" "$<TARGET_FILE:probe>" ${CMAKE_CURRENT_SOURCE_DIR}/tests/oracle_probe.py)
    set_tests_properties(conformance_download_localhost PROPERTIES TIMEOUT 300)
  endif()
  # Python developer front ends and the reference core (the original code, kept as oracle).
  add_test(NAME python_reference_compile
           COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/compile_check.py "${SNI_REF}" "${SNI_TOOLS}")
  add_test(NAME python_reference_core
           COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/core_check.py "${SNI_REF}")
  add_test(NAME python_gui_self_test COMMAND ${Python3_EXECUTABLE} -B "${SNI_TOOLS}/android_sdk_gui.py" --self-test)
  add_test(NAME python_cli_help
           COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_check.py "${SNI_REF}" "${SNI_TOOLS}")
endif()
