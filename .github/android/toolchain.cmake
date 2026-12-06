# Toolchain file for building the add-on for Android with the NDK.
#
# Kodi's add-on build system passes only CMAKE_TOOLCHAIN_FILE on to the add-on
# project, so everything the build needs is set here instead of on the command
# line. Set ANDROID_NDK_ROOT and KODI_ANDROID_ABI (arm64-v8a or armeabi-v7a) in the
# environment.

set(ANDROID_ABI $ENV{KODI_ANDROID_ABI})
set(ANDROID_PLATFORM android-24)
set(ANDROID_STL c++_static)

# Used by Kodi's cmake scripts for the platform tag (android-aarch64 / android-armv7)
# and for the "lib" prefix of the library file name.
set(CPU $ENV{KODI_ANDROID_ABI})
set(OS android)

include($ENV{ANDROID_NDK_ROOT}/build/cmake/android.toolchain.cmake)

# The NDK toolchain only searches the NDK sysroot for packages and headers. Kodi's
# add-on build system installs KodiConfig.cmake and the dev-kit headers on the host
# (CMAKE_PREFIX_PATH), so look there as well.
# Adding "/" as a find root keeps the host paths in CMAKE_PREFIX_PATH usable.
list(APPEND CMAKE_FIND_ROOT_PATH /)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
