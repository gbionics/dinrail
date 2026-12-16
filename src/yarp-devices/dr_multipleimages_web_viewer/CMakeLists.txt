# SPDX-FileCopyrightText: Generative Bionics S.R.L.
# SPDX-License-Identifier: BSD-3-Clause

find_package(httplib REQUIRED)
find_package(OpenSSL REQUIRED)

# The web application, embedded in the device so that there is nothing to install
set(_web_dir ${CMAKE_CURRENT_SOURCE_DIR}/web)
set(_web_files
  ${_web_dir}/index.html
  ${_web_dir}/style.css
  ${_web_dir}/app.js
  ${_web_dir}/livekit-client.umd.js
)
set(_web_assets
  "/index.html,text/html,${_web_dir}/index.html"
  "/style.css,text/css,${_web_dir}/style.css"
  "/app.js,text/javascript,${_web_dir}/app.js"
  "/livekit-client.umd.js,text/javascript,${_web_dir}/livekit-client.umd.js"
)
list(JOIN _web_assets "|" _web_assets)
set(_web_assets_cpp ${CMAKE_CURRENT_BINARY_DIR}/WebAssetsData.cpp)
add_custom_command(
  OUTPUT ${_web_assets_cpp}
  COMMAND ${CMAKE_COMMAND} "-DOUTPUT=${_web_assets_cpp}" "-DASSETS=${_web_assets}"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/EmbedWebAssets.cmake
  DEPENDS ${_web_files} ${CMAKE_CURRENT_SOURCE_DIR}/EmbedWebAssets.cmake
  COMMENT "Embedding the web application of dr_multipleimages_web_viewer"
  VERBATIM
)

# Code of the device, also used by the tests. The streaming of the images is the one of the NWS.
add_library(dinrail-multipleimages-web-viewer STATIC
  DinRailMultipleImagesWebViewer.cpp
  DinRailMultipleImagesWebViewer.h
  LiveKitToken.cpp
  LiveKitToken.h
  WebAssets.h
  ${_web_assets_cpp}
  ${CMAKE_CURRENT_SOURCE_DIR}/../dr_multipleimages_nws_livekit/DinRailMultipleImagesNWSLiveKit.cpp
)

target_include_directories(dinrail-multipleimages-web-viewer
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../dr_multipleimages_nws_livekit
)

target_link_libraries(dinrail-multipleimages-web-viewer
  PUBLIC
    dinrail-multipleimages-livekit
    httplib::httplib
    OpenSSL::Crypto
    YARP::YARP_os
    YARP::YARP_dev
)

set_property(TARGET dinrail-multipleimages-web-viewer PROPERTY FOLDER "Plugins/Device")

yarp_prepare_plugin(dr_multipleimages_web_viewer
  CATEGORY device
  TYPE DinRailMultipleImagesWebViewer
  INCLUDE DinRailMultipleImagesWebViewer.h
  EXTRA_CONFIG
    WRAPPER=dr_multipleimages_web_viewer
  DEFAULT ON
)

if(NOT SKIP_dr_multipleimages_web_viewer)
  yarp_add_plugin(dr_multipleimages_web_viewer)

  target_sources(dr_multipleimages_web_viewer
    PRIVATE
      DinRailMultipleImagesWebViewer.h
  )

  target_link_libraries(dr_multipleimages_web_viewer
    PRIVATE
      dinrail-multipleimages-web-viewer
      YARP::YARP_os
      YARP::YARP_dev
  )

  yarp_install(
    TARGETS dr_multipleimages_web_viewer
    EXPORT YARP_${YARP_PLUGIN_MASTER}
    COMPONENT ${YARP_PLUGIN_MASTER}
    LIBRARY DESTINATION ${YARP_DYNAMIC_PLUGINS_INSTALL_DIR}
    ARCHIVE DESTINATION ${YARP_STATIC_PLUGINS_INSTALL_DIR}
    YARP_INI DESTINATION ${YARP_PLUGIN_MANIFESTS_INSTALL_DIR}
  )

  set_property(TARGET dr_multipleimages_web_viewer PROPERTY FOLDER "Plugins/Device")

  if(BUILD_TESTING)
    add_subdirectory(tests)
  endif()
endif()
