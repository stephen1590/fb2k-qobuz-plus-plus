# The 32-bit variant of toolchain-clang-msvc.cmake. xwin needs both arches: --arch x86 --arch x86_64
#
# Usage (from repo root):
#   cmake -B build-clang-x86 -DCMAKE_TOOLCHAIN_FILE=toolchain-clang-msvc-x86.cmake
set(FOO_QOBUZ_ARCH x86)
set(FOO_QOBUZ_TARGET i686-pc-windows-msvc)
include("${CMAKE_CURRENT_LIST_DIR}/toolchain-clang-msvc.cmake")
