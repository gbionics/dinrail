# SPDX-FileCopyrightText: Generative Bionics S.R.L.
# SPDX-License-Identifier: BSD-3-Clause

yarp_prepare_plugin(dr_profilometer2d_nwc_yarp
  CATEGORY device
  TYPE DinRailProfilometer2DNWCYarp
  INCLUDE DinRailProfilometer2DNWCYarp.h
  EXTRA_CONFIG
    WRAPPER=dr_profilometer2d_nws_yarp
  DEFAULT ON
)

if(NOT SKIP_dr_profilometer2d_nwc_yarp)
  yarp_add_plugin(dr_profilometer2d_nwc_yarp)

  target_sources(dr_profilometer2d_nwc_yarp
    PRIVATE
      DinRailProfilometer2DNWCYarp.cpp
      DinRailProfilometer2DNWCYarp.h
  )

  target_link_libraries(dr_profilometer2d_nwc_yarp
    PRIVATE
      dinrail::dinrail
      dinrail-yarp-dev-idl
      YARP::YARP_os
      YARP::YARP_dev
  )

  yarp_install(
    TARGETS dr_profilometer2d_nwc_yarp
    EXPORT YARP_${YARP_PLUGIN_MASTER}
    COMPONENT ${YARP_PLUGIN_MASTER}
    LIBRARY DESTINATION ${YARP_DYNAMIC_PLUGINS_INSTALL_DIR}
    ARCHIVE DESTINATION ${YARP_STATIC_PLUGINS_INSTALL_DIR}
    YARP_INI DESTINATION ${YARP_PLUGIN_MANIFESTS_INSTALL_DIR}
  )

  set_property(TARGET dr_profilometer2d_nwc_yarp PROPERTY FOLDER "Plugins/Device")

  if(BUILD_TESTING)
    add_subdirectory(tests)
  endif()
endif()
