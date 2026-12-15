cmake_minimum_required(VERSION 3.22)
project(cs16q_android C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Gradle's debug variant would build the engine at -O0; Quake wants optimization either way.
set(CMAKE_C_FLAGS_DEBUG "-O2 -g1")
set(CMAKE_CXX_FLAGS_DEBUG "-O2 -g1")

set(CS16Q_DIR "${CMAKE_CURRENT_LIST_DIR}/../../..")   # .../cs16q (platform/, sources.cmake)

add_subdirectory(SDL)

# gl4es as a shared libgl4es.so: GLQuake's fixed-function GL 1.x calls -> GLES2.
# It is built from its own CMake project, so steer it: no X11/GBM, no init-at-load (VID_Init calls
# initialize_gl4es() once the ES context exists), logs to logcat.
set(NOX11 ON CACHE BOOL "" FORCE)
set(NO_GBM ON CACHE BOOL "" FORCE)
set(NO_INIT_CONSTRUCTOR ON CACHE BOOL "" FORCE)
set(USE_ANDROID_LOG ON CACHE BOOL "" FORCE)
set(DEFAULT_ES 2 CACHE STRING "" FORCE)
set(CS16Q_LIBDIR "${CMAKE_LIBRARY_OUTPUT_DIRECTORY}")
add_subdirectory(gl4es gl4es-build)
# gl4es points its output at its own source tree; put it back where Gradle packages libraries from.
set_target_properties(GL PROPERTIES OUTPUT_NAME gl4es)
if(CS16Q_LIBDIR)
  set_target_properties(GL PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CS16Q_LIBDIR}")
endif()

add_subdirectory(src)
