cmake_minimum_required(VERSION 3.16)
project(HollowCrownDX VERSION 1.0.0 LANGUAGES C CXX)

# Hollow Crown DX: the desktop C++ edition of hollow-crown.
#   hollow-crown         the game (raylib window, audio, input)
#   hollow-crown-server  headless multiplayer hub (presence + co-op world bosses)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(HC_SYSTEM_RAYLIB "Use an installed raylib instead of downloading it" OFF)
option(HC_BUILD_GAME "Build the game client (needs raylib)" ON)

if(MSVC)
  add_compile_options(/W3 /utf-8 /D_CRT_SECURE_NO_WARNINGS)
endif()

include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

# ---- nlohmann/json (saves + network messages)
FetchContent_Declare(json
  URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(json)

# ---- shared code: data tables, world generation, net protocol, server core
add_library(hc_common STATIC
  src/common/net.cpp
  src/common/server_core.cpp
  src/game/map.cpp
)
target_include_directories(hc_common PUBLIC src)
target_link_libraries(hc_common PUBLIC nlohmann_json::nlohmann_json)
if(WIN32)
  target_link_libraries(hc_common PUBLIC ws2_32)
else()
  find_package(Threads REQUIRED)
  target_link_libraries(hc_common PUBLIC Threads::Threads)
endif()

if(NOT MSVC)
  target_compile_options(hc_common PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# ---- dedicated server
add_executable(hollow-crown-server src/server/main.cpp)

# ---- co-op rules self-test (phase 9): coop-test prints PASS/FAIL per trading/party rule
add_executable(coop-test src/server/coop_test.cpp)
target_link_libraries(coop-test PRIVATE hc_common)
target_link_libraries(hollow-crown-server PRIVATE hc_common)

# ---- game
if(HC_BUILD_GAME)
  if(HC_SYSTEM_RAYLIB)
    find_package(raylib 5.0 REQUIRED)
  else()
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
    set(CUSTOMIZE_BUILD OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(raylib
      GIT_REPOSITORY https://github.com/raysan5/raylib.git
      GIT_TAG 5.5
      GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(raylib)
  endif()

  add_executable(hollow-crown
    src/game/main.cpp
    src/game/pad.cpp
    src/game/data.cpp
    src/game/state.cpp
    src/game/build.cpp
    src/game/look.cpp
    src/game/elements.cpp
    src/game/items.cpp
    src/game/economy.cpp
    src/game/progression.cpp
    src/game/endgame.cpp
    src/game/enemies.cpp
    src/game/econ_sim.cpp
    src/game/assets.cpp
    src/game/sfx.cpp
    src/game/fx.cpp
    src/game/entities.cpp
    src/game/world.cpp
    src/game/net_client.cpp
    src/game/ui.cpp
    src/game/ui_screens.cpp
  )
  target_link_libraries(hollow-crown PRIVATE hc_common raylib)
  if(NOT MSVC)
    target_compile_options(hollow-crown PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers
      $<$<AND:$<CXX_COMPILER_ID:GNU>,$<VERSION_GREATER_EQUAL:$<CXX_COMPILER_VERSION>,13>>:-Wno-dangling-reference>)
  endif()
  if(WIN32)
    set_target_properties(hollow-crown PROPERTIES WIN32_EXECUTABLE $<CONFIG:Release>)
    target_link_options(hollow-crown PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/ENTRY:mainCRTStartup>)
  endif()
  if(APPLE)
    target_link_libraries(hollow-crown PRIVATE "-framework IOKit" "-framework Cocoa" "-framework OpenGL")
  endif()

  # Copy the art next to the executable so it runs from the build folder.
  add_custom_command(TARGET hollow-crown POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets $<TARGET_FILE_DIR:hollow-crown>/assets)
endif()
