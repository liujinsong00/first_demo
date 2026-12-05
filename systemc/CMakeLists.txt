cmake_minimum_required(VERSION 3.16)
project(ai_memory_systemc VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# Point CMake at your Accellera SystemC install:
#   cmake -DSYSTEMC_HOME=/path/to/systemc -B build -S .
# or:
#   export SYSTEMC_HOME=/path/to/systemc
find_package(SystemC REQUIRED)

set(AI_MEM_DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/data")

add_library(ai_mem_core
  src/traffic_gen.cpp
  src/ucie_mem_if.cpp
  src/dram_controller.cpp
  src/stacked_dram_die.cpp
  src/qos_arbiter.cpp
  src/multi_channel_traffic.cpp
)

target_include_directories(ai_mem_core
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(ai_mem_core
  PUBLIC
    SystemC::systemc
)

add_executable(ai_mem_smoke
  sim/smoke_main.cpp
)

target_link_libraries(ai_mem_smoke
  PRIVATE
    ai_mem_core
)

target_compile_definitions(ai_mem_smoke
  PRIVATE
    AI_MEM_DATA_DIR="${AI_MEM_DATA_DIR}"
)

add_executable(ai_mem_calib
  sim/calib_main.cpp
)

target_link_libraries(ai_mem_calib
  PRIVATE
    ai_mem_core
)

target_compile_definitions(ai_mem_calib
  PRIVATE
    AI_MEM_DATA_DIR="${AI_MEM_DATA_DIR}"
)

# Copy reference tables next to build tree for convenience.
file(COPY "${AI_MEM_DATA_DIR}" DESTINATION "${CMAKE_BINARY_DIR}")

install(TARGETS ai_mem_smoke ai_mem_calib RUNTIME DESTINATION bin)
install(DIRECTORY data/ DESTINATION share/ai_mem/data)
