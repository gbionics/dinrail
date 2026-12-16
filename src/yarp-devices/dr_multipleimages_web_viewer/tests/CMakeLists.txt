# SPDX-FileCopyrightText: Generative Bionics S.R.L.
# SPDX-License-Identifier: BSD-3-Clause

# The device is tested with a mock of LiveKit, so no server is needed.
# The images are provided by dr_camera_fake, driven through its simulation interface.
add_executable(harness_device_DinRailMultipleImagesWebViewer
  DinRailMultipleImagesWebViewer_test.cpp
)

target_include_directories(harness_device_DinRailMultipleImagesWebViewer
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../dr_multipleimages_nwc_livekit/tests
    ${CMAKE_CURRENT_SOURCE_DIR}/../../dr_multipleimages_nwc_livekit
    ${CMAKE_CURRENT_SOURCE_DIR}/../../dr_camera_fake
)

target_link_libraries(harness_device_DinRailMultipleImagesWebViewer
  PRIVATE
    dinrail-multipleimages-web-viewer
    dinrail::dinrail-yarp-conversions
    YARP::YARP_os
    YARP::YARP_init
    YARP::YARP_dev
    Catch2::Catch2WithMain
)

# dr_camera_fake is a native device that the YARP wrapper loads at runtime.
add_dependencies(harness_device_DinRailMultipleImagesWebViewer dinrail-device-dr_camera_fake)

add_test(NAME harness_device_DinRailMultipleImagesWebViewer
         COMMAND harness_device_DinRailMultipleImagesWebViewer)
set_tests_properties(harness_device_DinRailMultipleImagesWebViewer
  PROPERTIES
    ENVIRONMENT "DINRAIL_PLUGIN_PATH=$<TARGET_FILE_DIR:dinrail-device-dr_camera_fake>"
)
