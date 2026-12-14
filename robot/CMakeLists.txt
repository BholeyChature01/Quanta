cmake_minimum_required(VERSION 3.20)
# QUANTA robot library for Linux boards (Raspberry Pi, Jetson, ...) and the simulated robot.
# The portable core lives in the Arduino library folder so the Arduino IDE and CMake build the
# same files.
project(quanta-robot LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(Threads REQUIRED)

# --- portable core: protocol, safety layer, follower (no OS, no network) ---
set(QUANTA_CORE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../firmware/arduino/QuantaClient/src)
add_library(quanta_core STATIC
  ${QUANTA_CORE_DIR}/quanta/protocol.cpp
  ${QUANTA_CORE_DIR}/quanta/follow.cpp
  ${QUANTA_CORE_DIR}/quanta/robot.cpp
  ${QUANTA_CORE_DIR}/quanta/ws_client.cpp
)
target_include_directories(quanta_core PUBLIC ${QUANTA_CORE_DIR})
if(MSVC)
  target_compile_options(quanta_core PRIVATE /W4 /permissive-)
else()
  target_compile_options(quanta_core PRIVATE -Wall -Wextra)
endif()

# --- WebSocket library (IXWebSocket, BSD-3), pinned to v13.0.0 ---
include(FetchContent)
set(USE_TLS OFF CACHE BOOL "" FORCE)
set(USE_ZLIB OFF CACHE BOOL "" FORCE)
set(IXWEBSOCKET_INSTALL OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(ixwebsocket
  GIT_REPOSITORY https://github.com/machinezone/IXWebSocket.git
  GIT_TAG 3d9c87b546f2eb9ac42f4f5d213ea0f191181fe7  # v13.0.0
  PATCH_COMMAND ${CMAKE_COMMAND} -DSRC=<SOURCE_DIR> -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/patch_ixwebsocket.cmake
  UPDATE_DISCONNECTED ON
)
FetchContent_MakeAvailable(ixwebsocket)

# --- quanta_robot: what a Linux robot program links (core + WebSocket transport) ---
add_library(quanta_robot STATIC src/ws_transport.cpp)
target_include_directories(quanta_robot PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(quanta_robot PUBLIC quanta_core ixwebsocket::ixwebsocket Threads::Threads)

# --- simulated robot: a test tool and a full example of the library ---
add_library(quanta_sim_world STATIC examples/sim_robot/world.cpp)
target_include_directories(quanta_sim_world PUBLIC examples/sim_robot)
target_link_libraries(quanta_sim_world PUBLIC quanta_core)
add_executable(quanta-sim-robot examples/sim_robot/main.cpp)
target_link_libraries(quanta-sim-robot PRIVATE quanta_robot quanta_sim_world)
if(WIN32)
  target_link_libraries(quanta-sim-robot PRIVATE winmm)
endif()

enable_testing()
add_executable(quanta-robot-tests
  tests/test_main.cpp tests/test_protocol.cpp tests/test_follow.cpp tests/test_robot.cpp
  tests/test_world.cpp tests/test_ws_client.cpp)
target_link_libraries(quanta-robot-tests PRIVATE quanta_core quanta_sim_world quanta_robot)
add_test(NAME quanta-robot-tests COMMAND quanta-robot-tests)
