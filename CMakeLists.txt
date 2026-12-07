cmake_minimum_required(VERSION 3.5...4.0)
project(pvr.epgstation2)

set(CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH} ${PROJECT_SOURCE_DIR})

find_package(Kodi REQUIRED)

include_directories(${KODI_INCLUDE_DIR}/.. # same include layout as the official PVR add-ons
                    ${PROJECT_SOURCE_DIR}/lib)

set(EPGSTATION2_SOURCES src/Addon.cpp
                        src/EpgStationClient.cpp
                        src/LiveDemux.cpp
                        src/LiveProxy.cpp
                        src/LiveStream.cpp
                        src/PositionStore.cpp
                        src/PvrClient.cpp
                        src/RecordedStream.cpp)

set(EPGSTATION2_HEADERS src/Addon.h
                        src/EpgStationClient.h
                        src/Genre.h
                        src/LiveDemux.h
                        src/LiveProxy.h
                        src/Mpeg2Field.h
                        src/LiveStream.h
                        src/PositionStore.h
                        src/PvrClient.h
                        src/RecordedStream.h
                        src/TsPcr.h
                        src/Settings.h
                        src/TitleUtil.h)

# TSDemux (lib/mpegts, GPL-2.0-or-later): MPEG-TS demultiplexer for live TV
file(GLOB MPEGTS_SOURCES ${PROJECT_SOURCE_DIR}/lib/mpegts/*.cpp)
file(GLOB MPEGTS_HEADERS ${PROJECT_SOURCE_DIR}/lib/mpegts/*.h)
list(APPEND EPGSTATION2_SOURCES ${MPEGTS_SOURCES})
list(APPEND EPGSTATION2_HEADERS ${MPEGTS_HEADERS})

if(WIN32)
  list(APPEND DEPLIBS ws2_32)
endif()

build_addon(pvr.epgstation2 EPGSTATION2 DEPLIBS)

include(CPack)
