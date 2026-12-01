# SPDX-FileCopyrightText: Generative Bionics S.R.L.
# SPDX-License-Identifier: BSD-3-Clause

add_executable(harness_device_DinRailProfilometer2DNWCYarp
  DinRailProfilometer2DNWCYarp_test.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../DinRailProfilometer2DNWCYarp.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../../dr_profilometer2d_nws_yarp/DinRailProfilometer2DNWSYarp.cpp
)

target_include_directories(harness_device_DinRailProfilometer2DNWCYarp
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/..
    ${CMAKE_CURRENT_SOURCE_DIR}/../../dr_profilometer2d_nws_yarp
)

target_link_libraries(harness_device_DinRailProfilometer2DNWCYarp
  PRIVATE
    dinrail::dinrail
    dinrail::dinrail-yarp-conversions
    dinrail-yarp-dev-idl
    YARP::YARP_os
    YARP::YARP_init
    YARP::YARP_dev
    Catch2::Catch2WithMain
)

add_test(NAME harness_device_DinRailProfilometer2DNWCYarp
         COMMAND harness_device_DinRailProfilometer2DNWCYarp)
