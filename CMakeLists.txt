# SPDX-FileCopyrightText: Generative Bionics S.R.L.
# SPDX-License-Identifier: BSD-3-Clause

cmake_minimum_required(VERSION 3.28.3)

# Main project
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/DinrailGlobalVersion.cmake)
project(dinrail
        VERSION ${dinrail_global_VERSION}
        LANGUAGES C CXX
        DESCRIPTION "A lightweight library for robot device abstractions")

include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/DinrailCMakeCommon.cmake)

### Global Options

# Optional YARP support
option(DINRAIL_USES_YARP "Enable drop-in support for YARP device drivers" OFF)

# Optional disable of interop plugins
option(DINRAIL_ENABLE_INTEROP_PLUGINS "Enable support for loading and using interop plugins." ON)
mark_as_advanced(DINRAIL_ENABLE_INTEROP_PLUGINS)

if(DINRAIL_USES_YARP AND NOT DINRAIL_ENABLE_INTEROP_PLUGINS)
  message(FATAL_ERROR "The DINRAIL_USES_YARP cmake option required the DINRAIL_ENABLE_INTEROP_PLUGINS to be set to ON.")
endif()

# Optional OpenCV support. OpenCV is confined to dinrail-camera and its consumers.
option(DINRAIL_USES_OPENCV "Build the interfaces that depend on OpenCV (dinrail-camera)" OFF)

# Optional LiveKit (WebRTC) support, used by the devices that stream images over the network
option(DINRAIL_USES_LIVEKIT "Build the devices that stream dinrail::IMultipleImages through LiveKit" OFF)
if(DINRAIL_USES_LIVEKIT AND NOT (DINRAIL_USES_YARP AND DINRAIL_USES_OPENCV))
  message(FATAL_ERROR "The DINRAIL_USES_LIVEKIT cmake option requires DINRAIL_USES_YARP and DINRAIL_USES_OPENCV to be set to ON.")
endif()

# Optional Python bindings
option(DINRAIL_COMPILE_PYTHON_BINDINGS "Flag that enables building the Python bindings" OFF)

add_subdirectory(src)

add_subdirectory(bindings)
