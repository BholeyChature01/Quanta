cmake_minimum_required(VERSION 3.20)
project(quanta-engine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(QUANTA_CUDA "Enable CUDA support" ON)
# GCC/Clang -march. Dev builds tune for this CPU (CLAUDE.md §6.2); release binaries use a
# portable baseline so they run on any x86-64 laptop (release.yml passes x86-64-v2).
set(QUANTA_MARCH "native" CACHE STRING "GCC/Clang -march value")

find_package(OpenMP REQUIRED)
find_package(Threads REQUIRED)

set(QUANTA_SOURCES
  src/main.cpp
  src/workloads/cpu/blur_cpu.cpp
  src/workloads/cpu/voxel_cpu.cpp
  src/workloads/cpu/matmul_cpu.cpp
  src/workloads/cpu/follow_cpu.cpp
  src/scheduler/cost_model.cpp
  src/scheduler/scheduler.cpp
  src/executors/executor.cpp
  src/profiler/gpu_monitor.cpp
  src/profiler/cpu_monitor.cpp
  src/bench/benchmark_runner.cpp
  src/demo/demo.cpp
  src/telemetry/json_line.cpp
  src/telemetry/telemetry.cpp
  src/telemetry/events.cpp
  src/demo/session.cpp
  src/live/live.cpp
  src/net/link_model.cpp
  src/net/robot_brain.cpp
  src/net/robot_server.cpp
)

if(QUANTA_CUDA)
  include(CheckLanguage)
  check_language(CUDA)
  if(CMAKE_CUDA_COMPILER)
    # Must be set before enable_language, which otherwise fills in nvcc's default (sm_75).
    # 120 = RTX 50-series GPU in use; override with -DCMAKE_CUDA_ARCHITECTURES=<cc>.
    if(NOT DEFINED CMAKE_CUDA_ARCHITECTURES)
      set(CMAKE_CUDA_ARCHITECTURES 120)
    endif()
    enable_language(CUDA)
    set(CMAKE_CUDA_STANDARD 17)
    set(CMAKE_CUDA_STANDARD_REQUIRED ON)
    list(APPEND QUANTA_SOURCES
      src/workloads/cuda/blur_cuda.cu
      src/workloads/cuda/voxel_cuda.cu
      src/workloads/cuda/matmul_cuda.cu
    src/workloads/cuda/follow_cuda.cu
    src/workloads/cuda/gpu_hog.cu
    )
    find_package(CUDAToolkit REQUIRED)  # headers for nvml.h / cuda_runtime.h in .cpp files
    set(QUANTA_HAS_CUDA 1)
    message(STATUS "QUANTA: CUDA enabled (architectures: ${CMAKE_CUDA_ARCHITECTURES})")
  else()
    set(QUANTA_HAS_CUDA 0)
    message(WARNING "QUANTA_CUDA=ON requested, but no CUDA compiler (nvcc) found. Building CPU-only.")
  endif()
else()
  set(QUANTA_HAS_CUDA 0)
  message(STATUS "QUANTA: CUDA disabled (CPU-only build)")
endif()

function(quanta_apply_compile_options target_name)
  target_include_directories(${target_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
  target_link_libraries(${target_name} PRIVATE OpenMP::OpenMP_CXX Threads::Threads quanta_core
    ixwebsocket::ixwebsocket)
  target_compile_definitions(${target_name} PRIVATE
    QUANTA_HAS_CUDA=${QUANTA_HAS_CUDA}
    QUANTA_GIT_COMMIT="${QUANTA_GIT_COMMIT}"
  )
  if(MSVC)
    target_compile_options(${target_name} PRIVATE
      $<$<COMPILE_LANGUAGE:CXX>:/O2 /W4 /permissive- /EHsc>
    )
  else()
    target_compile_options(${target_name} PRIVATE
      $<$<COMPILE_LANGUAGE:CXX>:-O3 -march=${QUANTA_MARCH} -Wall -Wextra>
    )
  endif()
  if(QUANTA_HAS_CUDA)
    target_include_directories(${target_name} PRIVATE ${CUDAToolkit_INCLUDE_DIRS})
    set_target_properties(${target_name} PROPERTIES
      CUDA_SEPARABLE_COMPILATION ON
      CUDA_RUNTIME_LIBRARY Static
    )
    target_compile_options(${target_name} PRIVATE
      $<$<COMPILE_LANGUAGE:CUDA>:-O3 --use_fast_math>
    )
    if(MSVC)  # CUDA 13 CCCL headers require MSVC's conforming preprocessor
      target_compile_options(${target_name} PRIVATE
        $<$<COMPILE_LANGUAGE:CUDA>:-Xcompiler=/Zc:preprocessor>)
    endif()
  endif()
endfunction()

# Capture git commit if available
execute_process(
  COMMAND git rev-parse --short HEAD
  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..
  OUTPUT_VARIABLE QUANTA_GIT_COMMIT
  OUTPUT_STRIP_TRAILING_WHITESPACE
  ERROR_QUIET
)
if(NOT QUANTA_GIT_COMMIT)
  set(QUANTA_GIT_COMMIT "unknown")
endif()

add_executable(quanta-engine ${QUANTA_SOURCES})
quanta_apply_compile_options(quanta-engine)

# Tests
enable_testing()
set(QUANTA_TEST_SOURCES
  tests/test_main.cpp
  tests/test_dashboard.cpp
  tests/test_robot_service.cpp
  src/net/link_model.cpp
  src/net/robot_brain.cpp
  src/net/robot_server.cpp
  src/telemetry/json_line.cpp
  src/telemetry/telemetry.cpp
  src/telemetry/events.cpp
  src/demo/session.cpp
  src/live/live.cpp
  src/workloads/cpu/blur_cpu.cpp
  src/workloads/cpu/voxel_cpu.cpp
  src/workloads/cpu/matmul_cpu.cpp
  src/workloads/cpu/follow_cpu.cpp
  src/scheduler/cost_model.cpp
  src/scheduler/scheduler.cpp
  src/executors/executor.cpp
  src/profiler/gpu_monitor.cpp
  src/profiler/cpu_monitor.cpp
)
if(QUANTA_HAS_CUDA)
  list(APPEND QUANTA_TEST_SOURCES
    src/workloads/cuda/blur_cuda.cu
    src/workloads/cuda/voxel_cuda.cu
    src/workloads/cuda/matmul_cuda.cu
    src/workloads/cuda/follow_cuda.cu
    src/workloads/cuda/gpu_hog.cu
  )
endif()

add_executable(quanta-tests ${QUANTA_TEST_SOURCES})
quanta_apply_compile_options(quanta-tests)
target_link_libraries(quanta-tests PRIVATE quanta_robot)  # robot side of the link tests
add_test(NAME quanta-tests COMMAND quanta-tests WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..)

# Robot library (shared protocol codec + simulated robot), built and tested with the engine.
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../robot ${CMAKE_BINARY_DIR}/robot)
