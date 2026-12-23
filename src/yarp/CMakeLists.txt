# SPDX-FileCopyrightText: Generative Bionics S.R.L.
# SPDX-License-Identifier: BSD-3-Clause

cmake_minimum_required(VERSION 3.28.3)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/DinrailGlobalVersion.cmake)
project(dinrail-yarp
        VERSION ${dinrail_global_VERSION}
        LANGUAGES C CXX
        DESCRIPTION "YARP compatibility support for dinrail.")

if(PROJECT_IS_TOP_LEVEL)
    include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/DinrailCMakeCommon.cmake)
    find_package(dinrail REQUIRED)
endif()

find_package(YARP REQUIRED COMPONENTS os dev)

# Conversion support between dinrail and YARP value types.
add_library(dinrail-yarp-conversions
    dinrail/YarpProfilometer2DAdapters.cpp
    dinrail/YarpProfilometer2DAdapters.h
    dinrail/YarpBatteryAdapters.cpp
    dinrail/YarpBatteryAdapters.h
    dinrail/YarpControlBoardAdapters.cpp
    dinrail/YarpControlBoardAdapters.h
    dinrail/YarpMultipleAnalogSensorsAdapters.cpp
    dinrail/YarpMultipleAnalogSensorsAdapters.h
    dinrail/YarpJoypadAdapters.cpp
    dinrail/YarpJoypadAdapters.h
    dinrail/YarpDeviceFromDinrail.h
    dinrail/YarpPreciselyTimedAdapters.cpp
    dinrail/YarpPreciselyTimedAdapters.h
    dinrail/YarpPropertyConverter.cpp
    dinrail/YarpPropertyConverter.h
    dinrail/YarpStampConverter.cpp
    dinrail/YarpStampConverter.h
    dinrail/YarpStatusConverter.cpp
    dinrail/YarpStatusConverter.h
)
add_library(dinrail::dinrail-yarp-conversions ALIAS dinrail-yarp-conversions)

# IMultipleImages has no YARP equivalent, and it depends on OpenCV
if(DINRAIL_USES_OPENCV)
    if(NOT TARGET dinrail::dinrail-camera)
        find_package(dinrail-camera REQUIRED)
    endif()
    target_sources(dinrail-yarp-conversions PRIVATE
        dinrail/YarpMultipleImagesAdapters.cpp
        dinrail/YarpMultipleImagesAdapters.h
    )
    target_link_libraries(dinrail-yarp-conversions PUBLIC dinrail::dinrail-camera)
endif()


target_link_libraries(dinrail-yarp-conversions    PUBLIC
        dinrail::dinrail
        YARP::YARP_dev
        YARP::YARP_os
)

target_include_directories(dinrail-yarp-conversions
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

add_library(dinrail-interop-yarp SHARED
    dinrail/DinrailDeviceFromYarp.cpp
    dinrail/DinrailDeviceFromYarp.h
    dinrail/YarpInteropPlugin.cpp
    dinrail/YarpInteropPlugin.h
)

target_link_libraries(dinrail-interop-yarp
    PRIVATE
        dinrail::dinrail
        dinrail::dinrail-yarp-conversions
        YARP::YARP_dev
        YARP::YARP_os
        sharedlibpp::sharedlibpp
)

target_include_directories(dinrail-interop-yarp
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

if(BUILD_TESTING)
    add_subdirectory(test)
endif()

# Install the library
install(TARGETS dinrail-yarp-conversions
    EXPORT ${PROJECT_NAME})

install(TARGETS dinrail-interop-yarp)

# Install the public headers (the plugin headers are intentionally not installed)
install(FILES
    ${CMAKE_CURRENT_SOURCE_DIR}/dinrail/YarpProfilometer2DAdapters.h
    ${CMAKE_CURRENT_SOURCE_DIR}/dinrail/YarpBatteryAdapters.h
    ${CMAKE_CURRENT_SOURCE_DIR}/dinrail/YarpControlBoardAdapters.h
    ${CMAKE_CURRENT_SOURCE_DIR}/dinrail/YarpMultipleAnalogSensorsAdapters.h
    ${CMAKE_CURRENT_SOURCE_DIR}/dinrail/YarpJoypadAdapters.h
    ${CMAKE_CURRENT_SOURCE_DIR}/dinrail/YarpDeviceFromDinrail.h
    ${CMAKE_CURRENT_SOURCE_DIR}/dinrail/YarpPreciselyTimedAdapters.h
    ${CMAKE_CURRENT_SOURCE_DIR}/dinrail/YarpPropertyConverter.h
    ${CMAKE_CURRENT_SOURCE_DIR}/dinrail/YarpStampConverter.h
    ${CMAKE_CURRENT_SOURCE_DIR}/dinrail/YarpStatusConverter.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/dinrail)

if(DINRAIL_USES_OPENCV)
    install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/dinrail/YarpMultipleImagesAdapters.h
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/dinrail)
endif()

include(InstallBasicPackageFiles)
# Workaround for https://github.com/robotology/ycm-cmake-modules/pull/481
set(_name "dinrail-yarp")
set(_dinrail_yarp_dependencies "YARP COMPONENTS os dev")
if(DINRAIL_USES_OPENCV)
    list(APPEND _dinrail_yarp_dependencies "dinrail-camera")
endif()
install_basic_package_files(${PROJECT_NAME}
                            COMPATIBILITY AnyNewerVersion
                            EXPORT ${PROJECT_NAME}
                            VARS_PREFIX ${PROJECT_NAME}
                            NAMESPACE dinrail-yarp::
                            CONFIG_TEMPLATE ${CMAKE_CURRENT_SOURCE_DIR}/dinrail-yarp-config.cmake.in
                            LOWERCASE_FILENAMES
                            DEPENDENCIES ${_dinrail_yarp_dependencies})
