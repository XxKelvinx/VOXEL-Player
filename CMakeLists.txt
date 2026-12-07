cmake_minimum_required(VERSION 3.20)
project(VOXEL_Player VERSION 1.0.0 LANGUAGES C CXX RC)

if(NOT WIN32)
  message(FATAL_ERROR "VOXEL Player is a Windows program")
endif()
if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build configuration" FORCE)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(VOXEL_PLAYER_LIBJXL "Decode JPEG XL covers with the built-in libjxl (otherwise through Windows)" ON)

# ---- LX-VOXEL decoder (0.65 or newer): the git submodule, a local tree, or a download of the main branch
set(LXVOXEL_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/LX-VOXEL" CACHE PATH "LX-VOXEL source tree")
if(NOT EXISTS "${LXVOXEL_SOURCE_DIR}/CMakeLists.txt")
  include(FetchContent)
  FetchContent_Declare(lxvoxel GIT_REPOSITORY https://github.com/XxKelvinx/LX-VOXEL.git GIT_TAG main GIT_SHALLOW TRUE)
  FetchContent_GetProperties(lxvoxel)
  if(NOT lxvoxel_POPULATED)
    FetchContent_Populate(lxvoxel)
  endif()
  set(LXVOXEL_SOURCE_DIR "${lxvoxel_SOURCE_DIR}")
endif()
set(LXVOXEL_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(LXVOXEL_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LXVOXEL_LIBJXL OFF CACHE BOOL "" FORCE)  # the player has its own decoder-only libjxl
add_subdirectory("${LXVOXEL_SOURCE_DIR}" lxvoxel EXCLUDE_FROM_ALL)

# ---- libjxl (decoder only, static)
if(VOXEL_PLAYER_LIBJXL)
  include(cmake/libjxl.cmake)
endif()

# ---- the player
string(REPLACE "." "," VOXEL_PLAYER_RC_VERSION "${PROJECT_VERSION}.0")
add_executable(voxel-player WIN32
  src/main.cpp src/engine.cpp src/cover_decode.cpp src/install.cpp
  "${LXVOXEL_SOURCE_DIR}/src/dsp/huge_alloc.cpp"
  res/voxel-player.rc)
target_compile_definitions(voxel-player PRIVATE
  UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00
  VOXEL_PLAYER_VERSION_W=L"${PROJECT_VERSION}")
configure_file(res/version.h.in "${CMAKE_CURRENT_BINARY_DIR}/version.h" @ONLY)
target_include_directories(voxel-player PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(voxel-player PRIVATE lxvoxel_decoder_core
  winmm windowscodecs ole32 oleaut32 uuid uxtheme shlwapi shell32 gdi32 user32 dwmapi comdlg32 advapi32)
if(VOXEL_PLAYER_LIBJXL)
  target_compile_definitions(voxel-player PRIVATE VOXEL_PLAYER_LIBJXL)
  target_link_libraries(voxel-player PRIVATE voxel_jxl)
endif()
lxvoxel_apply_optimizations(voxel-player)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  # one file without DLLs; the LX decoder wants a large stack (reserved, not committed)
  target_link_options(voxel-player PRIVATE -municode -static -static-libgcc -static-libstdc++ -Wl,--stack,268435456)
elseif(MSVC)
  target_link_options(voxel-player PRIVATE /STACK:268435456)
endif()
install(TARGETS voxel-player RUNTIME DESTINATION .)
