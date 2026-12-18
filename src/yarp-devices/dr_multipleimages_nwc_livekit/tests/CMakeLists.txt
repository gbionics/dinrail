# SPDX-FileCopyrightText: Generative Bionics S.R.L.
# SPDX-License-Identifier: BSD-3-Clause

# The devices are compiled in the test with a mock of LiveKit, so no server is needed.
# The images are provided by dr_camera_fake, driven through its simulation interface.
add_executable(harness_device_DinRailMultipleImagesLiveKit
  DinRailMultipleImagesLiveKit_test.cpp
  MockLiveKit.h
  ${CMAKE_CURRENT_SOURCE_DIR}/../DinRailMultipleImagesNWCLiveKit.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../../dr_multipleimages_nws_livekit/DinRailMultipleImagesNWSLiveKit.cpp
)

target_include_directories(harness_device_DinRailMultipleImagesLiveKit
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/..
    ${CMAKE_CURRENT_SOURCE_DIR}/../../dr_multipleimages_nws_livekit
    ${CMAKE_CURRENT_SOURCE_DIR}/../../dr_camera_fake
)

target_link_libraries(harness_device_DinRailMultipleImagesLiveKit
  PRIVATE
    dinrail-multipleimages-livekit
    dinrail::dinrail-yarp-conversions
    YARP::YARP_os
    YARP::YARP_init
    YARP::YARP_dev
    Catch2::Catch2WithMain
)

# dr_camera_fake is a native device that the YARP wrapper loads at runtime.
add_dependencies(harness_device_DinRailMultipleImagesLiveKit dinrail-device-dr_camera_fake)

add_test(NAME harness_device_DinRailMultipleImagesLiveKit
         COMMAND harness_device_DinRailMultipleImagesLiveKit)
set_tests_properties(harness_device_DinRailMultipleImagesLiveKit
  PROPERTIES
    ENVIRONMENT "DINRAIL_PLUGIN_PATH=$<TARGET_FILE_DIR:dinrail-device-dr_camera_fake>"
)
