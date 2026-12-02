// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include <catch2/catch_test_macros.hpp>

#include <dinrail/IMultipleImages.h>

TEST_CASE("Predefined image formats", "[MultipleImages]")
{
    using dinrail::ImageFormat;

    REQUIRE(dinrail::imageFormatToOpenCVType(ImageFormat::BGR8) == CV_8UC3);
    REQUIRE(dinrail::imageFormatToOpenCVType(ImageFormat::BGRA8) == CV_8UC4);
    REQUIRE(dinrail::imageFormatToOpenCVType(ImageFormat::DEPTH16) == CV_16UC1);

    cv::Mat image;
    image.create(4, 6, dinrail::imageFormatToOpenCVType(ImageFormat::DEPTH16));
    REQUIRE(dinrail::hasImageFormat(image, ImageFormat::DEPTH16));
    REQUIRE_FALSE(dinrail::hasImageFormat(image, ImageFormat::BGR8));
    REQUIRE_FALSE(dinrail::hasImageFormat(cv::Mat(), ImageFormat::BGRA8));
}

TEST_CASE("MultipleImagesData::allImagesValid", "[MultipleImages]")
{
    dinrail::MultipleImagesData data;
    REQUIRE(data.allImagesValid());

    data.images["left"].valid = true;
    data.images["right"].valid = true;
    REQUIRE(data.allImagesValid());

    data.images["right"].valid = false;
    REQUIRE_FALSE(data.allImagesValid());
}
