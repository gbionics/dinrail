# SPDX-FileCopyrightText: Generative Bionics S.R.L.
# SPDX-License-Identifier: BSD-3-Clause

yarp_prepare_plugin(dr_battery_nwc_yarp
  CATEGORY device
  TYPE DrBatteryNwcYarp
  INCLUDE DrBatteryNWCYarp.h
  EXTRA_CONFIG WRAPPER=dr_battery_nws_yarp
  DEFAULT ON
)

if(NOT SKIP_dr_battery_nwc_yarp)
  yarp_add_plugin(dr_battery_nwc_yarp)
  target_sources(dr_battery_nwc_yarp PRIVATE DrBatteryNWCYarp.cpp DrBatteryNWCYarp.h)
  target_link_libraries(dr_battery_nwc_yarp PRIVATE
    dinrail::dinrail dinrail-yarp-dev-idl YARP::YARP_os YARP::YARP_dev)

  yarp_install(TARGETS dr_battery_nwc_yarp
    EXPORT YARP_${YARP_PLUGIN_MASTER}
    COMPONENT ${YARP_PLUGIN_MASTER}
    LIBRARY DESTINATION ${YARP_DYNAMIC_PLUGINS_INSTALL_DIR}
    ARCHIVE DESTINATION ${YARP_STATIC_PLUGINS_INSTALL_DIR}
    YARP_INI DESTINATION ${YARP_PLUGIN_MANIFESTS_INSTALL_DIR}
  )

  set_property(TARGET dr_battery_nwc_yarp PROPERTY FOLDER "Plugins/Device")

  if(BUILD_TESTING)
    add_executable(DrBatteryNWCYarpTest DrBatteryNWCYarpTest.cpp DrBatteryNWCYarp.cpp
      ${CMAKE_CURRENT_SOURCE_DIR}/../dr_battery_nws_yarp/DrBatteryNWSYarp.cpp)
    target_include_directories(DrBatteryNWCYarpTest PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}/../dr_battery_nws_yarp)
    target_link_libraries(DrBatteryNWCYarpTest PRIVATE
      dinrail::dinrail dinrail-yarp-dev-idl
      YARP::YARP_os YARP::YARP_dev YARP::YARP_init Catch2::Catch2WithMain)
    add_dependencies(DrBatteryNWCYarpTest dr_battery_nwc_yarp dr_battery_nws_yarp)
    add_test(NAME DrBatteryNWCYarpTest COMMAND DrBatteryNWCYarpTest)
    set_tests_properties(DrBatteryNWCYarpTest PROPERTIES TIMEOUT 30)
  endif()
endif()
