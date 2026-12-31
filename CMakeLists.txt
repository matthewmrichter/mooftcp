cmake_minimum_required(VERSION 3.16)
project(mooftcp_core C)

option(MT_SANITIZE "Build host tests with ASan+UBSan" ON)

option(MT_TEST_HOOKS "Compile test-only hooks (spy callbacks)" ON)
if(MT_TEST_HOOKS)
  add_compile_definitions(MT_TEST_HOOKS)
endif()

# MoofTCP Lite (docs/dev/RELEASE.md "Variants"): no DHCP client. core/mt_dhcp.c and the DHCP-only
# tests are left out, MT_NO_DHCP compiles the hooks away. Use a separate build dir (build-lite).
option(MT_NO_DHCP "Build MoofTCP Lite: without the DHCP client" OFF)
if(MT_NO_DHCP)
  add_compile_definitions(MT_NO_DHCP)
endif()

# Perf builds (task 14): run-time TCP timing levers (mt_tune_set, Control 0x4D55). Never in a release. Use build-tune.
option(MT_TUNE "Build the perf configuration with run-time timing levers" OFF)
if(MT_TUNE)
  add_compile_definitions(MT_TUNE)
endif()

# Perf builds (task 18): the echo-path trace (mac/glue/mt_trace.h, Control 0x4D56). Only with MT_TUNE. Use build-tune-trace.
option(MT_TRACE "Build the perf configuration with the echo-path trace (needs MT_TUNE)" OFF)
if(MT_TRACE)
  if(NOT MT_TUNE)
    message(FATAL_ERROR "MT_TRACE needs MT_TUNE (perf builds only)")
  endif()
  add_compile_definitions(MT_TRACE)
endif()

add_compile_options(-std=c99 -Wall -Wextra -Werror -g)
if(MT_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

file(GLOB MT_CORE_SRC CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/core/*.c)
if(MT_NO_DHCP)
  list(FILTER MT_CORE_SRC EXCLUDE REGEX "/mt_dhcp\\.c$")
endif()
add_library(mtcore STATIC ${MT_CORE_SRC})
target_include_directories(mtcore PUBLIC ${CMAKE_SOURCE_DIR}/core)

file(GLOB MT_HELPER_SRC CONFIGURE_DEPENDS
     ${CMAKE_SOURCE_DIR}/tests/net.c ${CMAKE_SOURCE_DIR}/tests/pair.c)
set(MT_TEST_LIBS mtcore)
if(MT_HELPER_SRC)
  add_library(mthelp STATIC ${MT_HELPER_SRC})
  target_link_libraries(mthelp PUBLIC mtcore)
  set(MT_TEST_LIBS mthelp)
endif()

# The MacTCP PB dispatcher (mac/glue/mt_pb*.c), host-built against the fake OS layer
# tests/pbfake.c (mt_os.h). Packed PB structs: taking a member's address is an error.
file(GLOB MT_GLUE_SRC CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/mac/glue/mt_pb*.c)
list(APPEND MT_GLUE_SRC ${CMAKE_SOURCE_DIR}/mac/glue/mt_gate.c ${CMAKE_SOURCE_DIR}/mac/glue/mt_enet_wd.c
     ${CMAKE_SOURCE_DIR}/mac/glue/mt_enet_mp.c
     ${CMAKE_SOURCE_DIR}/mac/glue/mt_enet_pump.c ${CMAKE_SOURCE_DIR}/mac/glue/mt_trace.c)
if(MT_GLUE_SRC)
  add_library(mtglue STATIC ${MT_GLUE_SRC} ${CMAKE_SOURCE_DIR}/tests/pbfake.c)
  target_include_directories(mtglue PUBLIC ${CMAKE_SOURCE_DIR}/mac/glue
                             ${CMAKE_SOURCE_DIR}/mac/include ${CMAKE_SOURCE_DIR}/tests)
  target_compile_options(mtglue PRIVATE -Werror=address-of-packed-member)
  target_link_libraries(mtglue PUBLIC ${MT_TEST_LIBS})
  set(MT_TEST_LIBS mtglue)
endif()

# Control panel field logic (mac/cdev/cfg_edit.c, portable), host-built.
add_library(mtcdev STATIC ${CMAKE_SOURCE_DIR}/mac/cdev/cfg_edit.c ${CMAKE_SOURCE_DIR}/mac/cdev/cdev_logic.c)
target_include_directories(mtcdev PUBLIC ${CMAKE_SOURCE_DIR}/mac/cdev ${CMAKE_SOURCE_DIR}/mac/glue ${CMAKE_SOURCE_DIR}/mac/include)
target_link_libraries(mtcdev PUBLIC ${MT_TEST_LIBS})
set(MT_TEST_LIBS mtcdev)

# Installer planner and executor (mac/installer/inst_plan.c, inst_exec.c, portable), host-built.
add_library(mtinst STATIC ${CMAKE_SOURCE_DIR}/mac/installer/inst_plan.c ${CMAKE_SOURCE_DIR}/mac/installer/inst_exec.c
            ${CMAKE_SOURCE_DIR}/mac/installer/inst_auto.c)
target_include_directories(mtinst PUBLIC ${CMAKE_SOURCE_DIR}/mac/installer)
target_link_libraries(mtinst PUBLIC ${MT_TEST_LIBS})
set(MT_TEST_LIBS mtinst)

# The run file parser shared with the Phase 0 tools (mac/common/runid_parse.c, no Toolbox), host-built.
add_library(mtrunid STATIC ${CMAKE_SOURCE_DIR}/mac/common/runid_parse.c)
target_include_directories(mtrunid PUBLIC ${CMAKE_SOURCE_DIR}/mac/common)
target_link_libraries(mtrunid PUBLIC ${MT_TEST_LIBS})
set(MT_TEST_LIBS mtrunid)

# MoofTCPTune's presets and cfg parser (mac/mooftcptune/tune_parse.c, portable), host-built.
add_library(mttuneparse STATIC ${CMAKE_SOURCE_DIR}/mac/mooftcptune/tune_parse.c)
target_include_directories(mttuneparse PUBLIC ${CMAKE_SOURCE_DIR}/mac/mooftcptune)
target_link_libraries(mttuneparse PUBLIC ${MT_TEST_LIBS})
set(MT_TEST_LIBS mttuneparse)

enable_testing()
file(GLOB MT_TEST_SRC CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/tests/test_*.c)
if(MT_NO_DHCP)   # the client and the driver's DHCP mode do not exist in Lite
  list(REMOVE_ITEM MT_TEST_SRC ${CMAKE_SOURCE_DIR}/tests/test_dhcp.c ${CMAKE_SOURCE_DIR}/tests/test_pb_dhcp.c)
endif()
if(NOT MT_TUNE)   # the run-time levers exist only in the perf configuration (build-tune)
  list(REMOVE_ITEM MT_TEST_SRC ${CMAKE_SOURCE_DIR}/tests/test_tune.c ${CMAKE_SOURCE_DIR}/tests/test_enet_pump.c)
endif()
if(NOT MT_TRACE)  # the echo-path trace exists only in the tune+trace configuration (build-tune-trace)
  list(REMOVE_ITEM MT_TEST_SRC ${CMAKE_SOURCE_DIR}/tests/test_trace.c)
endif()
foreach(src ${MT_TEST_SRC})
  get_filename_component(name ${src} NAME_WE)
  add_executable(${name} ${src})
  target_include_directories(${name} PRIVATE ${CMAKE_SOURCE_DIR}/tests)
  target_link_libraries(${name} ${MT_TEST_LIBS})
  set_target_properties(${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
  target_compile_definitions(${name} PRIVATE MT_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  add_test(NAME ${name} COMMAND ${name})
endforeach()

# KeyLat host-side logic (scripts/keylatsrv.py): parsing, baseline, report
find_program(MT_PYTHON3 python3)
if(MT_PYTHON3)
  add_test(NAME test_keylat_py COMMAND ${MT_PYTHON3} ${CMAKE_SOURCE_DIR}/tests/test_keylat.py)
  # the echo-path trace's PC side (scripts/trace-echo.py, task 18): parsing MoofDiag's TR lines, rounds, medians
  add_test(NAME test_trace_echo_py COMMAND ${MT_PYTHON3} -I ${CMAKE_SOURCE_DIR}/tests/test_trace_echo.py)
  # the moofctl plugin (scripts/moofctl-plugins/mooftcp.py); exits 77 (ctest "Skipped") when moofagent's moofctl.py is not found
  add_test(NAME test_mooftcp_plugin COMMAND ${MT_PYTHON3} -I ${CMAKE_SOURCE_DIR}/tests/test_mooftcp_plugin.py)
  set_tests_properties(test_mooftcp_plugin PROPERTIES SKIP_RETURN_CODE 77)
  # the Mac builds' version (scripts/mkvers.py): parsing, the packed 'vers' bytes, development versions from git
  add_test(NAME test_mkvers_py COMMAND ${MT_PYTHON3} -I ${CMAKE_SOURCE_DIR}/tests/test_mkvers.py)
endif()
