# Toolchain file for building the add-on for Android with the NDK.
#
# Kodi's add-on build system passes only CMAKE_TOOLCHAIN_FILE on to the add-on
# project, so everything the build needs is set here instead of on the command
# line. Set ANDROID_NDK_ROOT, KODI_ANDROID_ABI (arm64-v8a or armeabi-v7a) and
# KODI_ADDON_DEPENDS_PATH in the environment.

set(ANDROID_ABI $ENV{KODI_ANDROID_ABI})
set(ANDROID_PLATFORM android-24)
set(ANDROID_STL c++_static)

# Used by Kodi's cmake scripts for the platform tag (android-aarch64 / android-armv7)
# and for the "lib" prefix of the library file name.
set(CPU $ENV{KODI_ANDROID_ABI})
set(OS android)

include($ENV{ANDROID_NDK_ROOT}/build/cmake/android.toolchain.cmake)

# Kodi's add-on build system passes CMAKE_PREFIX_PATH to the add-on project as a list,
# and with this toolchain only its first entry survives, so the generated
# KodiConfig.cmake (in <ADDON_DEPENDS_PATH>/lib/kodi) is not found. Point CMake at it
# directly. Set KODI_ADDON_DEPENDS_PATH in the environment (build/build/depends).
if(DEFINED ENV{KODI_ADDON_DEPENDS_PATH})
  set(Kodi_DIR $ENV{KODI_ADDON_DEPENDS_PATH}/lib/kodi)
endif()

# The NDK toolchain only searches the NDK sysroot for packages and headers; let CMake
# look at the host paths as well.
list(APPEND CMAKE_FIND_ROOT_PATH /)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
