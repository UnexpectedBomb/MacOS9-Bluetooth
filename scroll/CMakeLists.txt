cmake_minimum_required(VERSION 3.16)
project(ScrollHook C)

# 68K: configure this directory with the m68k Retro68 toolchain. The result, a flat piece of code, is
# compiled into the PowerPC driver as data (see ../CMakeLists.txt).
add_executable(ScrollHook hook.c)
set_target_properties(ScrollHook PROPERTIES OUTPUT_NAME ScrollHook.flt LINK_FLAGS -Wl,--mac-flat)
