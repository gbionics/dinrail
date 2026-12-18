# SPDX-FileCopyrightText: Generative Bionics S.R.L.
# SPDX-License-Identifier: BSD-3-Clause

# Code shared by dr_multipleimages_nws_livekit and dr_multipleimages_nwc_livekit.

find_package(OpenCV 5 REQUIRED COMPONENTS core imgproc)
find_package(nlohmann_json REQUIRED)
find_package(OpenSSL REQUIRED)

add_library(dinrail-multipleimages-livekit STATIC
    DepthPacking.cpp
    DepthPacking.h
    ImageStreamTransform.cpp
    ImageStreamTransform.h
    LiveKitSdkTransport.cpp
    LiveKitToken.cpp
    LiveKitToken.h
    LiveKitTransport.cpp
    LiveKitTransport.h
    MultipleImagesLiveKitProtocol.cpp
    MultipleImagesLiveKitProtocol.h
    PrecisePeriodicThread.cpp
    PrecisePeriodicThread.h
    PreciseSleep.cpp
    PreciseSleep.h
)

target_include_directories(dinrail-multipleimages-livekit
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
)

target_link_libraries(dinrail-multipleimages-livekit
    PUBLIC
        dinrail::dinrail
        dinrail::dinrail-camera
        LiveKit::livekit
        opencv_core
        opencv_imgproc
        nlohmann_json::nlohmann_json
        OpenSSL::Crypto
        YARP::YARP_os
)

set_property(TARGET dinrail-multipleimages-livekit PROPERTY FOLDER "Plugins/Device")
