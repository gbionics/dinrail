# SPDX-FileCopyrightText: Generative Bionics S.R.L.
# SPDX-License-Identifier: BSD-3-Clause

yarp_prepare_plugin(dr_2d_profile_sensor_nws_yarp
  CATEGORY device
  TYPE DinRail2DProfileSensorNWSYarp
  INCLUDE DinRail2DProfileSensorNWSYarp.h
  EXTRA_CONFIG
    WRAPPER=dr_2d_profile_sensor_nws_yarp
  DEFAULT ON
)

if(NOT SKIP_dr_2d_profile_sensor_nws_yarp)
  yarp_add_plugin(dr_2d_profile_sensor_nws_yarp)

  target_sources(dr_2d_profile_sensor_nws_yarp
    PRIVATE
      DinRail2DProfileSensorNWSYarp.cpp
      DinRail2DProfileSensorNWSYarp.h
  )

  target_link_libraries(dr_2d_profile_sensor_nws_yarp
    PRIVATE
      dinrail::dinrail
      dinrail::dinrail-yarp-conversions
      dinrail-yarp-dev-idl
      YARP::YARP_os
      YARP::YARP_dev
  )

  yarp_install(
    TARGETS dr_2d_profile_sensor_nws_yarp
    EXPORT YARP_${YARP_PLUGIN_MASTER}
    COMPONENT ${YARP_PLUGIN_MASTER}
    LIBRARY DESTINATION ${YARP_DYNAMIC_PLUGINS_INSTALL_DIR}
    ARCHIVE DESTINATION ${YARP_STATIC_PLUGINS_INSTALL_DIR}
    YARP_INI DESTINATION ${YARP_PLUGIN_MANIFESTS_INSTALL_DIR}
  )

  set_property(TARGET dr_2d_profile_sensor_nws_yarp PROPERTY FOLDER "Plugins/Device")
endif()
