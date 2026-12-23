# SPDX-FileCopyrightText: Generative Bionics S.R.L.
# SPDX-License-Identifier: BSD-3-Clause

find_package(Catch2 3 REQUIRED)

add_executable(DrCameraFakeTest DrCameraFakeTest.cpp)
target_link_libraries(DrCameraFakeTest
    PRIVATE
        dinrail::dinrail-camera
        Catch2::Catch2WithMain
)
add_dependencies(DrCameraFakeTest dinrail-device-dr_camera_fake)
add_test(NAME DrCameraFakeTest COMMAND DrCameraFakeTest)

# Tests must find plugins from the build tree even when the project is not installed.
set_tests_properties(DrCameraFakeTest
    PROPERTIES
        ENVIRONMENT "DINRAIL_PLUGIN_PATH=$<TARGET_FILE_DIR:dinrail-device-dr_camera_fake>"
)
