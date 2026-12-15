# cs16q: GLQuake (id Software, GPL) with an SDL3 platform layer.
#   desktop:  cmake -S . -B build -DSDL3_DIR=<SDL3 install>/lib/cmake/SDL3 -DGL4ES_INCLUDE=<gl4es>/include
#   Android:  see android/ (Gradle project; builds libmain.so + libgl4es.so + SDL3)
cmake_minimum_required(VERSION 3.16)
project(cs16q C)

set(GL4ES_INCLUDE "" CACHE PATH "gl4es/include (or any dir holding GL/gl.h)")
find_package(SDL3 REQUIRED CONFIG)
include(${CMAKE_CURRENT_LIST_DIR}/sources.cmake)

add_executable(cs16q ${CS16Q_ENGINE} ${CS16Q_PLATFORM})
target_include_directories(cs16q PRIVATE ${WQ} ${GL4ES_INCLUDE})
target_compile_definitions(cs16q PRIVATE ${CS16Q_DEFS})
target_compile_options(cs16q PRIVATE ${CS16Q_C_FLAGS})
target_link_libraries(cs16q PRIVATE SDL3::SDL3 m dl)

# Unit tests for the studio model validator (no SDL/GL needed at run time): cmake ... -DCS16Q_TESTS=ON
option(CS16Q_TESTS "build tests" OFF)
if(CS16Q_TESTS)
  add_executable(studio_test tests/studio_test.c engine/studio.c engine/studio_pose.c engine/studio_draw.c)
  target_link_libraries(studio_test PRIVATE m)
  target_include_directories(studio_test PRIVATE engine)
  target_compile_options(studio_test PRIVATE -std=gnu89 -g -O1 -fsanitize=address,undefined)
  target_link_options(studio_test PRIVATE -fsanitize=address,undefined)
endif()
