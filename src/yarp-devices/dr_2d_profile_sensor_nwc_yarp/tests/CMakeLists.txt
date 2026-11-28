# SPDX-FileCopyrightText: Generative Bionics S.R.L.
# SPDX-License-Identifier: BSD-3-Clause

add_executable(harness_device_DinRail2DProfileSensorNWCYarp
  DinRail2DProfileSensorNWCYarp_test.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../DinRail2DProfileSensorNWCYarp.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../../dr_2d_profile_sensor_nws_yarp/DinRail2DProfileSensorNWSYarp.cpp
)

target_include_directories(harness_device_DinRail2DProfileSensorNWCYarp
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/..
    ${CMAKE_CURRENT_SOURCE_DIR}/../../dr_2d_profile_sensor_nws_yarp
)

target_link_libraries(harness_device_DinRail2DProfileSensorNWCYarp
  PRIVATE
    dinrail::dinrail
    dinrail::dinrail-yarp-conversions
    dinrail-yarp-dev-idl
    YARP::YARP_os
    YARP::YARP_init
    YARP::YARP_dev
    Catch2::Catch2WithMain
)

add_test(NAME harness_device_DinRail2DProfileSensorNWCYarp
         COMMAND harness_device_DinRail2DProfileSensorNWCYarp)
