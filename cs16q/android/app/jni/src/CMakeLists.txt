cmake_minimum_required(VERSION 3.22)
project(cs16q_main C CXX)

include(${CS16Q_DIR}/sources.cmake)

add_library(main SHARED ${CS16Q_ENGINE} ${CS16Q_PLATFORM})
target_include_directories(main PRIVATE ${WQ} ${CMAKE_CURRENT_LIST_DIR}/../gl4es/include)
target_compile_definitions(main PRIVATE ${CS16Q_DEFS})
target_compile_options(main PRIVATE $<$<COMPILE_LANGUAGE:C>:${CS16Q_C_FLAGS}>)
target_link_libraries(main PRIVATE SDL3::SDL3 GL log m dl)
