# SPDX-FileCopyrightText: Generative Bionics S.R.L.
# SPDX-License-Identifier: BSD-3-Clause

yarp_prepare_plugin(dr_multipleimages_nws_livekit
  CATEGORY device
  TYPE DinRailMultipleImagesNWSLiveKit
  INCLUDE DinRailMultipleImagesNWSLiveKit.h
  EXTRA_CONFIG
    WRAPPER=dr_multipleimages_nws_livekit
  DEFAULT ON
)

if(NOT SKIP_dr_multipleimages_nws_livekit)
  yarp_add_plugin(dr_multipleimages_nws_livekit)

  target_sources(dr_multipleimages_nws_livekit
    PRIVATE
      DinRailMultipleImagesNWSLiveKit.cpp
      DinRailMultipleImagesNWSLiveKit.h
  )

  target_link_libraries(dr_multipleimages_nws_livekit
    PRIVATE
      dinrail-multipleimages-livekit
      YARP::YARP_os
      YARP::YARP_dev
  )

  yarp_install(
    TARGETS dr_multipleimages_nws_livekit
    EXPORT YARP_${YARP_PLUGIN_MASTER}
    COMPONENT ${YARP_PLUGIN_MASTER}
    LIBRARY DESTINATION ${YARP_DYNAMIC_PLUGINS_INSTALL_DIR}
    ARCHIVE DESTINATION ${YARP_STATIC_PLUGINS_INSTALL_DIR}
    YARP_INI DESTINATION ${YARP_PLUGIN_MANIFESTS_INSTALL_DIR}
  )

  set_property(TARGET dr_multipleimages_nws_livekit PROPERTY FOLDER "Plugins/Device")
endif()
