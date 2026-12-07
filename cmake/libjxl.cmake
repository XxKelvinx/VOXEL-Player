# libjxl, decoder only, linked statically: JPEG XL covers decode inside the player (multithreaded, SIMD through
# highway) and need nothing from Windows. A local tree (with third_party/highway and third_party/skcms) is used
# when present, otherwise CMake downloads the libjxl release with the submodules it needs.
set(VOXEL_LIBJXL_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libjxl" CACHE PATH "libjxl source tree")
if(NOT EXISTS "${VOXEL_LIBJXL_SOURCE_DIR}/third_party/highway/CMakeLists.txt")
  include(FetchContent)
  FetchContent_Declare(libjxl
    GIT_REPOSITORY https://github.com/libjxl/libjxl.git
    GIT_TAG v0.11.1
    GIT_SHALLOW TRUE
    GIT_SUBMODULES third_party/highway third_party/skcms third_party/brotli)
  FetchContent_GetProperties(libjxl)
  if(NOT libjxl_POPULATED)
    FetchContent_Populate(libjxl)
  endif()
  set(VOXEL_LIBJXL_SOURCE_DIR "${libjxl_SOURCE_DIR}")
endif()

set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
foreach(opt TOOLS DOXYGEN MANPAGES BENCHMARK EXAMPLES JNI SJPEG OPENEXR VIEWERS TCMALLOC PLUGINS FUZZERS DEVTOOLS
            JPEGLI TRANSCODE_JPEG COVERAGE)
  set(JPEGXL_ENABLE_${opt} OFF CACHE BOOL "" FORCE)
endforeach()
set(JPEGXL_ENABLE_SKCMS ON CACHE BOOL "" FORCE)
set(JPEGXL_BUNDLE_LIBPNG OFF CACHE BOOL "" FORCE)
set(JPEGXL_ENABLE_JPEGLI_LIBJPEG OFF CACHE BOOL "" FORCE)
if(MINGW)
  # GCC on Windows does not align the stack to 32 bytes for AVX values, and the aligned moves it emits crash in
  # libjxl's AVX2/AVX-512 paths. The assembler turns them into unaligned moves (same speed on current CPUs).
  string(APPEND CMAKE_C_FLAGS " -Wa,-muse-unaligned-vector-move")
  string(APPEND CMAKE_CXX_FLAGS " -Wa,-muse-unaligned-vector-move")
endif()
add_subdirectory("${VOXEL_LIBJXL_SOURCE_DIR}" libjxl EXCLUDE_FROM_ALL)

add_library(voxel_jxl INTERFACE)
target_link_libraries(voxel_jxl INTERFACE jxl_dec jxl_threads)
target_compile_definitions(voxel_jxl INTERFACE JXL_STATIC_DEFINE JXL_THREADS_STATIC_DEFINE)
