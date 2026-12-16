# cs16q: source lists shared by the desktop build (CMakeLists.txt) and the Android build (android/app/jni/src).
set(WQ ${CMAKE_CURRENT_LIST_DIR}/../WinQuake)
set(CS16Q_ENGINE
  cl_demo cl_input cl_main cl_parse cl_tent chase cmd common console crc cvar
  gl_draw gl_mesh gl_model gl_refrag gl_rlight gl_rmain gl_rmisc gl_rsurf gl_screen gl_warp
  host host_cmd keys menu mathlib
  net_dgrm net_loop net_main net_vcr net_udp net_bsd
  pr_cmds pr_edict pr_exec r_part sbar sv_main sv_phys sv_move sv_user
  zone view wad world snd_dma snd_mem snd_mix)
list(TRANSFORM CS16Q_ENGINE PREPEND ${WQ}/)
list(TRANSFORM CS16Q_ENGINE APPEND .c)
set(CS16Q_PLATFORM
  ${CMAKE_CURRENT_LIST_DIR}/platform/sys_sdl.c ${CMAKE_CURRENT_LIST_DIR}/platform/gl_vid_sdl.c
  ${CMAKE_CURRENT_LIST_DIR}/platform/in_sdl.c ${CMAKE_CURRENT_LIST_DIR}/platform/snd_sdl.c
  ${CMAKE_CURRENT_LIST_DIR}/platform/cd_null.c
  # GoldSrc studio ("MDL") models: validator + engine glue
  ${CMAKE_CURRENT_LIST_DIR}/engine/studio.c ${CMAKE_CURRENT_LIST_DIR}/engine/studio_pose.c ${CMAKE_CURRENT_LIST_DIR}/engine/studio_anim.c ${CMAKE_CURRENT_LIST_DIR}/engine/studio_draw.c ${CMAKE_CURRENT_LIST_DIR}/engine/gl_studio.c
  # CS 1.6 client effects: scope overlay + zoom, bullet decals, muzzle flash glow
  ${CMAKE_CURRENT_LIST_DIR}/engine/gl_csfx.c
  # GoldSrc maps and textures: validators (no engine dependencies)
  ${CMAKE_CURRENT_LIST_DIR}/engine/bsp30.c ${CMAKE_CURRENT_LIST_DIR}/engine/wad3.c
  # CS 1.6 menu from GameMenu.res + language files
  ${CMAKE_CURRENT_LIST_DIR}/engine/kv.c ${CMAKE_CURRENT_LIST_DIR}/engine/gl_resmenu.c
  # CS 1.6 player movement (ReGameDLL_CS pm_shared port) + Quake server glue
  ${CMAKE_CURRENT_LIST_DIR}/engine/pm_cs.c ${CMAKE_CURRENT_LIST_DIR}/engine/sv_pm.c
  # CS 1.6 weapon logic (no engine dependencies)
  ${CMAKE_CURRENT_LIST_DIR}/engine/wpn_cs.c ${CMAKE_CURRENT_LIST_DIR}/engine/material_cs.c ${CMAKE_CURRENT_LIST_DIR}/engine/sv_wpn.c)
set(CS16Q_DEFS GLQUAKE id386=0)
# Quake is 1996 C: old-style declarations, tentative definitions, and assembly paths we do not use.
# The -Wno flags keep clang (Android NDK) from turning old pointer/int sloppiness into hard errors.
set(CS16Q_C_FLAGS -fcommon -std=gnu89 -w)
if(CMAKE_C_COMPILER_ID MATCHES "Clang")
  list(APPEND CS16Q_C_FLAGS -Wno-incompatible-function-pointer-types -Wno-int-conversion
       -Wno-implicit-int -Wno-implicit-function-declaration -Wno-incompatible-pointer-types)
endif()
