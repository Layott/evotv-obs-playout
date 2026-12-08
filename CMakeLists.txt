cmake_minimum_required(VERSION 3.28...3.30)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(${_name} VERSION ${_version})

option(ENABLE_FRONTEND_API "Use obs-frontend-api for UI functionality" OFF)
option(ENABLE_QT "Use Qt functionality" OFF)

include(compilerconfig)
include(defaults)
include(helpers)

add_library(${CMAKE_PROJECT_NAME} MODULE)

find_package(libobs REQUIRED)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::libobs)

if(ENABLE_FRONTEND_API)
  find_package(obs-frontend-api REQUIRED)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::obs-frontend-api)
endif()

if(ENABLE_QT)
  find_package(Qt6 REQUIRED COMPONENTS Widgets Core Network)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE Qt6::Core Qt6::Widgets Qt6::Network)
  target_compile_options(
    ${CMAKE_PROJECT_NAME}
    PRIVATE $<$<C_COMPILER_ID:Clang,AppleClang>:-Wno-quoted-include-in-framework-header -Wno-comma>
  )
  set_target_properties(
    ${CMAKE_PROJECT_NAME}
    PROPERTIES AUTOMOC ON AUTOUIC ON AUTORCC ON
  )
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

target_sources(
  ${CMAKE_PROJECT_NAME}
  PRIVATE
    src/plugin-main.cpp
    src/rundown.cpp
    src/rundown.hpp
    src/media-probe.cpp
    src/media-probe.hpp
    src/settings.cpp
    src/settings.hpp
    src/secret-store.cpp
    src/secret-store.hpp
    src/now-airing.cpp
    src/now-airing.hpp
    src/playout-http.cpp
    src/playout-http.hpp
    src/publish-core.cpp
    src/publish-core.hpp
    src/publisher.cpp
    src/publisher.hpp
    src/sync-core.cpp
    src/sync-core.hpp
    src/library-service.cpp
    src/library-service.hpp
    src/sync-service.cpp
    src/sync-service.hpp
    src/playout-engine.cpp
    src/playout-engine.hpp
    src/playout-dock.cpp
    src/playout-dock.hpp
    src/dialogs.cpp
    src/dialogs.hpp
    src/startup.cpp
    src/startup.hpp
    src/clock-check.cpp
    src/clock-check.hpp
    src/calendar-view.cpp
    src/calendar-view.hpp
)

if(WIN32)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE mfplat mfreadwrite mfuuid ole32 crypt32 propsys shell32 uuid)
endif()

# Keep the build machine's folder out of the shipped dll (the debug path it carries); the dll only records the pdb name.
if(MSVC)
  target_link_options(${CMAKE_PROJECT_NAME} PRIVATE /PDBALTPATH:%_PDB%)
endif()

# Unit tests: a plain executable with its own asserts (Qt Test is not in the deps).
enable_testing()
add_executable(rundown-tests tests/rundown-tests.cpp src/rundown.cpp src/rundown.hpp)
target_link_libraries(rundown-tests PRIVATE Qt6::Core)
set_target_properties(rundown-tests PROPERTIES AUTOMOC ON)
add_custom_command(
  TARGET rundown-tests
  POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:rundown-tests> $<TARGET_FILE_DIR:rundown-tests>
  COMMAND_EXPAND_LISTS
)
add_test(NAME rundown-tests COMMAND rundown-tests)

# Publishing tests: payloads, XMLTV, settings migration, retry decisions (Qt Core only, no OBS).
add_executable(
  publish-tests
  tests/publish-tests.cpp
  src/publish-core.cpp
  src/publish-core.hpp
  src/sync-core.cpp
  src/sync-core.hpp
  src/rundown.cpp
  src/rundown.hpp
  src/settings.cpp
  src/settings.hpp
  src/secret-store.cpp
  src/secret-store.hpp
)
target_link_libraries(publish-tests PRIVATE Qt6::Core)
if(WIN32)
  target_link_libraries(publish-tests PRIVATE crypt32)
endif()
set_target_properties(publish-tests PROPERTIES AUTOMOC ON)
add_custom_command(
  TARGET publish-tests
  POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:publish-tests> $<TARGET_FILE_DIR:publish-tests>
  COMMAND_EXPAND_LISTS
)
add_test(NAME publish-tests COMMAND publish-tests)

# Library and two way sync tests: file ids, relative paths, library payload, merge rules, outbox, cursor paging.
add_executable(
  sync-tests
  tests/sync-tests.cpp
  src/sync-core.cpp
  src/sync-core.hpp
  src/publish-core.cpp
  src/publish-core.hpp
  src/rundown.cpp
  src/rundown.hpp
  src/settings.cpp
  src/settings.hpp
  src/secret-store.cpp
  src/secret-store.hpp
)
target_link_libraries(sync-tests PRIVATE Qt6::Core)
if(WIN32)
  target_link_libraries(sync-tests PRIVATE crypt32)
endif()
set_target_properties(sync-tests PROPERTIES AUTOMOC ON)
add_custom_command(
  TARGET sync-tests
  POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:sync-tests> $<TARGET_FILE_DIR:sync-tests>
  COMMAND_EXPAND_LISTS
)
add_test(NAME sync-tests COMMAND sync-tests)

set_target_properties_plugin(${CMAKE_PROJECT_NAME} PROPERTIES OUTPUT_NAME ${_name})

# Media Foundation length probe test (needs a clip made by tools/make-test-clips.mjs).
if(WIN32)
  add_executable(probe-test tests/probe-test.cpp src/media-probe.cpp src/media-probe.hpp)
  target_link_libraries(probe-test PRIVATE Qt6::Core mfplat mfreadwrite mfuuid ole32 propsys)
  set_target_properties(probe-test PROPERTIES AUTOMOC ON)
  add_custom_command(
    TARGET probe-test
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:probe-test> $<TARGET_FILE_DIR:probe-test>
    COMMAND_EXPAND_LISTS
  )
endif()
