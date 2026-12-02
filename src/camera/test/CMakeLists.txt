# SPDX-FileCopyrightText: Generative Bionics S.R.L.
# SPDX-License-Identifier: BSD-3-Clause

# These are test-only dependencies
find_package(Catch2 3 REQUIRED)

add_executable(MultipleImagesTest MultipleImagesTest.cpp)
target_link_libraries(MultipleImagesTest
    PRIVATE
        dinrail::dinrail-camera
        Catch2::Catch2WithMain
)
add_test(NAME MultipleImagesTest COMMAND MultipleImagesTest)
