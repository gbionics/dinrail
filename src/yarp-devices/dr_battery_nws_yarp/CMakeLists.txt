yarp_prepare_plugin(dr_battery_nws_yarp
  CATEGORY device
  TYPE DrBatteryNwsYarp
  INCLUDE DrBatteryNWSYarp.h
  EXTRA_CONFIG WRAPPER=dr_battery_nws_yarp
  DEFAULT ON
)

if(NOT SKIP_dr_battery_nws_yarp)
  yarp_add_plugin(dr_battery_nws_yarp)
  target_sources(dr_battery_nws_yarp PRIVATE DrBatteryNWSYarp.cpp DrBatteryNWSYarp.h)
  target_link_libraries(dr_battery_nws_yarp PRIVATE
    dinrail::dinrail dinrail-yarp-dev-idl YARP::YARP_os YARP::YARP_dev)

  yarp_install(TARGETS dr_battery_nws_yarp
    EXPORT YARP_${YARP_PLUGIN_MASTER}
    COMPONENT ${YARP_PLUGIN_MASTER}
    LIBRARY DESTINATION ${YARP_DYNAMIC_PLUGINS_INSTALL_DIR}
    ARCHIVE DESTINATION ${YARP_STATIC_PLUGINS_INSTALL_DIR}
    YARP_INI DESTINATION ${YARP_PLUGIN_MANIFESTS_INSTALL_DIR}
  )

  if(BUILD_TESTING)
    add_executable(DrBatteryNWSYarpTest DrBatteryNWSYarpTest.cpp DrBatteryNWSYarp.cpp)
    target_link_libraries(DrBatteryNWSYarpTest PRIVATE
      dinrail::dinrail dinrail-yarp-dev-idl
      YARP::YARP_os YARP::YARP_dev YARP::YARP_init Catch2::Catch2WithMain)
    add_dependencies(DrBatteryNWSYarpTest dr_battery_nws_yarp)
    add_test(NAME DrBatteryNWSYarpTest COMMAND DrBatteryNWSYarpTest)
    set_tests_properties(DrBatteryNWSYarpTest PROPERTIES TIMEOUT 20)
  endif()
endif()