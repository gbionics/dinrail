# SPDX-FileCopyrightText: Generative Bionics S.R.L.
# SPDX-License-Identifier: BSD-3-Clause

cmake_minimum_required(VERSION 3.28.3)

project(dinrail-yarp-devices
        LANGUAGES C CXX
        DESCRIPTION "dinrail YARP devices.")

if(PROJECT_IS_TOP_LEVEL)
    include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/DinrailCMakeCommon.cmake)
    find_package(dinrail REQUIRED COMPONENTS yarp)
endif()

find_package(YARP REQUIRED COMPONENTS os dev)
find_package(spdlog REQUIRED)

if(BUILD_TESTING)
	find_package(Catch2 REQUIRED)
endif()

# Warning: the <package> option of yarp_configure_plugins_installation should be different from the plugin names
yarp_configure_plugins_installation(dinrail_yarp_devices)

# Code shared among devices and tests
add_subdirectory(shared)

add_subdirectory(dr_profilometer2d_nwc_yarp)
add_subdirectory(dr_profilometer2d_nws_yarp)
add_subdirectory(dr_controlboard_nwc_yarp)
add_subdirectory(dr_controlboard_nws_yarp)
add_subdirectory(dr_controlboard_remapper)

include(${CMAKE_CURRENT_SOURCE_DIR}/DinrailAddYarpDevice.cmake)
add_subdirectory(dr_battery_fake)
add_subdirectory(dr_controlboard_fake)
add_subdirectory(dr_multiplenalogsensors_fake)

if(DINRAIL_USES_OPENCV)
    # The camera devices depend on OpenCV
    add_subdirectory(dr_camera_fake)
endif()

if(DINRAIL_USES_LIVEKIT)
    # Devices that stream dinrail::IMultipleImages through LiveKit.
    # The LiveKit C++ SDK is not available as a conda package: install it (see
    # https://github.com/livekit/client-sdk-cpp/releases) and add its prefix to CMAKE_PREFIX_PATH,
    # or set LiveKit_DIR to its lib/cmake/LiveKit folder.
    find_package(LiveKit 1.14 CONFIG REQUIRED)
    if(BUILD_TESTING AND NOT TARGET dinrail-device-dr_camera_fake)
        add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../camera-devices/fake/dr_camera_fake
                         ${CMAKE_CURRENT_BINARY_DIR}/native_dr_camera_fake)
    endif()
    add_subdirectory(multipleimages_livekit_shared)
    add_subdirectory(dr_multipleimages_nws_livekit)
    add_subdirectory(dr_multipleimages_nwc_livekit)
    add_subdirectory(dr_multipleimages_web_viewer)
endif()
