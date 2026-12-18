// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include <dinrail/Device.h>
#include <dinrail/IMultipleImages.h>
#include <dinrail/Parameters.h>

#include <catch2/catch_test_macros.hpp>

#include <opencv2/core.hpp>

#include <chrono>
#include <string>
#include <vector>

using namespace std::chrono_literals;

namespace
{

dinrail::Parameters cameraParameters(int width = 8, int height = 6)
{
    dinrail::Parameters options;
    options.put("device", "dr_camera_fake");
    options.put("width", width);
    options.put("height", height);
    return options;
}

bool sameImage(const cv::Mat& a, const cv::Mat& b)
{
    return a.size() == b.size() && a.type() == b.type()
           && cv::countNonZero(a.reshape(1) != b.reshape(1)) == 0;
}

} // namespace

TEST_CASE("dr_camera_fake provides black images until the simulator sets them", "[camera][device]")
{
    dinrail::Device device;
    REQUIRE(device.open(cameraParameters()));
    dinrail::IMultipleImages* camera = nullptr;
    REQUIRE(device.view(camera));
    dinrail::IMultipleImagesSimulation* simulation = nullptr;
    REQUIRE(device.view(simulation));

    std::vector<std::string> names;
    REQUIRE(camera->getImageNames(names).ok());
    CHECK(names == std::vector<std::string>{"rgb", "depth"});

    dinrail::MultipleImagesData data;
    REQUIRE(camera->getImages(data).ok());
    REQUIRE(data.images.size() == 2);
    CHECK(data.allImagesValid());
    CHECK(data.stamp.time == 0ns);
    CHECK(dinrail::hasImageFormat(data.images.at("rgb").image, dinrail::ImageFormat::BGR8));
    CHECK(dinrail::hasImageFormat(data.images.at("depth").image, dinrail::ImageFormat::DEPTH16));
    CHECK(data.images.at("rgb").image.size() == cv::Size(8, 6));
    CHECK(cv::countNonZero(data.images.at("depth").image) == 0);

    REQUIRE(device.close());
}

TEST_CASE("dr_camera_fake reports the images set by the simulator", "[camera][device]")
{
    dinrail::Parameters options = cameraParameters();
    dinrail::Parameters& images = options.addGroup("images");
    images.addGroup("left").put("format", "bgr8");
    images.addGroup("right").put("format", "bgra8");
    images.addGroup("depth").put("format", "depth16");
    dinrail::Device device;
    REQUIRE(device.open(options));
    dinrail::IMultipleImages* camera = nullptr;
    REQUIRE(device.view(camera));
    dinrail::IMultipleImagesSimulation* simulation = nullptr;
    REQUIRE(device.view(simulation));

    dinrail::MultipleImagesData set;
    set.stamp = {5ms, 3};
    set.images["left"].image = cv::Mat(6, 8, CV_8UC3, cv::Scalar(1, 2, 3));
    set.images["left"].status = dinrail::ImageState::VALID;
    set.images["left"].stamp = set.stamp;
    set.images["right"].image = cv::Mat(6, 8, CV_8UC4, cv::Scalar(4, 5, 6, 255));
    set.images["right"].status = dinrail::ImageState::NOT_SYNCHRONIZED;
    set.images["right"].stamp = {4ms, 2};
    set.images["depth"].status = dinrail::ImageState::MISSING;
    REQUIRE(simulation->setImages(set).ok());

    dinrail::MultipleImagesData data;
    REQUIRE(camera->getImages(data).ok());
    CHECK(data.stamp.time == 5ms);
    CHECK(data.stamp.sequenceNumber == 3);
    CHECK(sameImage(data.images.at("left").image, set.images.at("left").image));
    CHECK(data.images.at("left").status.state() == dinrail::ImageState::VALID);
    CHECK(sameImage(data.images.at("right").image, set.images.at("right").image));
    CHECK(data.images.at("right").status.state() == dinrail::ImageState::NOT_SYNCHRONIZED);
    CHECK(data.images.at("right").stamp.time == 4ms);
    CHECK(data.images.at("depth").status.state() == dinrail::ImageState::MISSING);

    SECTION("The memory of the output images is reused")
    {
        const std::uint8_t* pixels = data.images.at("left").image.data;
        REQUIRE(camera->getImages(data).ok());
        CHECK(data.images.at("left").image.data == pixels);
    }

    SECTION("The output is returned as a copy")
    {
        data.images.at("left").image.setTo(cv::Scalar(9, 9, 9));
        dinrail::MultipleImagesData again;
        REQUIRE(camera->getImages(again).ok());
        CHECK(again.images.at("left").image.at<cv::Vec3b>(0, 0) == cv::Vec3b(1, 2, 3));
    }

    SECTION("Entries that do not belong to the device are removed")
    {
        data.images["other"];
        REQUIRE(camera->getImages(data).ok());
        CHECK(data.images.size() == 3);
    }

    SECTION("Invalid images do not change anything")
    {
        dinrail::MultipleImagesData invalid;
        invalid.stamp = {9ms, 9};
        invalid.images["left"].image = cv::Mat(6, 8, CV_8UC3, cv::Scalar(7, 7, 7));
        invalid.images["left"].status = dinrail::ImageState::VALID;
        invalid.images["depth"].image = cv::Mat(6, 8, CV_8UC3);
        invalid.images["depth"].status = dinrail::ImageState::VALID;
        CHECK(simulation->setImages(invalid).code() == dinrail::StatusCode::InvalidArgument);

        invalid.images["depth"].image = cv::Mat(6, 8, CV_16UC1);
        invalid.images["left"].image = cv::Mat(5, 8, CV_8UC3);
        CHECK(simulation->setImages(invalid).code() == dinrail::StatusCode::InvalidArgument);

        invalid.images["left"].image = cv::Mat(6, 8, CV_8UC3);
        invalid.images["unknown"].status = dinrail::ImageState::MISSING;
        CHECK(simulation->setImages(invalid).code() == dinrail::StatusCode::NotFound);

        REQUIRE(camera->getImages(data).ok());
        CHECK(data.stamp.time == 5ms);
        CHECK(data.images.at("left").image.at<cv::Vec3b>(0, 0) == cv::Vec3b(1, 2, 3));
    }
}

TEST_CASE("dr_camera_fake provides and simulates the calibration", "[camera][device]")
{
    dinrail::Device device;
    REQUIRE(device.open(cameraParameters(64, 48)));
    dinrail::IMultipleImages* camera = nullptr;
    REQUIRE(device.view(camera));
    dinrail::IMultipleImagesSimulation* simulation = nullptr;
    REQUIRE(device.view(simulation));

    dinrail::CameraIntrinsics intrinsics;
    REQUIRE(camera->getImageIntrinsics("rgb", intrinsics).ok());
    CHECK(intrinsics.cameraMatrix(0, 2) == 32.0);
    CHECK(intrinsics.cameraMatrix(1, 2) == 24.0);
    CHECK_FALSE(intrinsics.hasDistortion());
    CHECK(camera->getImageIntrinsics("other", intrinsics).code() == dinrail::StatusCode::NotFound);

    dinrail::CameraIntrinsics simulated;
    simulated.cameraMatrix = cv::Matx33d(100, 0, 30, 0, 110, 20, 0, 0, 1);
    simulated.distortionModel = "plumb_bob";
    simulated.distortionCoefficients = std::vector<double>{0.1, 0.2, 0, 0, 0};
    REQUIRE(simulation->setImageIntrinsics("depth", simulated).ok());
    REQUIRE(camera->getImageIntrinsics("depth", intrinsics).ok());
    CHECK(intrinsics.cameraMatrix(1, 1) == 110.0);
    CHECK(intrinsics.hasDistortion());
    CHECK(simulation->setImageIntrinsics("other", simulated).code()
          == dinrail::StatusCode::NotFound);

    std::unordered_map<std::string, std::string> frameNames;
    REQUIRE(camera->getImagesFrameNames(frameNames).ok());
    CHECK(frameNames
          == std::unordered_map<std::string, std::string>{{"rgb", "rgb_optical_frame"},
                                                          {"depth", "depth_optical_frame"}});
    REQUIRE(simulation->setImagesFrameNames({{"depth", "tof"}}).ok());
    REQUIRE(camera->getImagesFrameNames(frameNames).ok());
    CHECK(frameNames.at("depth") == "tof");
    CHECK(frameNames.at("rgb") == "rgb_optical_frame");
    CHECK(simulation->setImagesFrameNames({{"other", "x"}}).code()
          == dinrail::StatusCode::NotFound);

    // Each image frame is a valid reference frame, in which all the cameras are in the same
    // position
    dinrail::ImagesExtrinsics extrinsics;
    REQUIRE(camera->getImagesExtrinsics("rgb_optical_frame", extrinsics).ok());
    CHECK(extrinsics.transforms.size() == 2);
    CHECK(extrinsics.transforms.at("depth") == cv::Matx44d::eye());
    CHECK(camera->getImagesExtrinsics("base", extrinsics).code() == dinrail::StatusCode::NotFound);

    dinrail::ImagesExtrinsics simulatedExtrinsics;
    simulatedExtrinsics.stamp = {2ms, 1};
    simulatedExtrinsics.transforms["rgb"] = cv::Matx44d::eye();
    simulatedExtrinsics.transforms["rgb"](0, 3) = 0.25;
    REQUIRE(simulation->setImagesExtrinsics("base", simulatedExtrinsics).ok());
    REQUIRE(camera->getImagesExtrinsics("base", extrinsics).ok());
    CHECK(extrinsics.stamp.time == 2ms);
    CHECK(extrinsics.transforms.size() == 2);
    CHECK(extrinsics.transforms.at("rgb")(0, 3) == 0.25);
    CHECK(extrinsics.transforms.at("depth") == cv::Matx44d::eye());

    simulatedExtrinsics.transforms["other"] = cv::Matx44d::eye();
    CHECK(simulation->setImagesExtrinsics("base", simulatedExtrinsics).code()
          == dinrail::StatusCode::NotFound);
}

TEST_CASE("dr_camera_fake generates a test pattern", "[camera][device]")
{
    dinrail::Parameters options = cameraParameters(64, 48);
    options.put("test_pattern", true);
    dinrail::Parameters& images = options.addGroup("images");
    images.addGroup("rgb").put("format", "bgra8");
    images.addGroup("depth").put("format", "depth16");
    dinrail::Device device;
    REQUIRE(device.open(options));
    dinrail::IMultipleImages* camera = nullptr;
    REQUIRE(device.view(camera));

    dinrail::MultipleImagesData first;
    dinrail::MultipleImagesData second;
    REQUIRE(camera->getImages(first).ok());
    REQUIRE(camera->getImages(second).ok());
    CHECK(second.stamp.sequenceNumber == first.stamp.sequenceNumber + 1);
    CHECK(second.stamp.time > first.stamp.time);
    CHECK(first.allImagesValid());
    CHECK(dinrail::hasImageFormat(first.images.at("rgb").image, dinrail::ImageFormat::BGRA8));
    CHECK(first.images.at("rgb").stamp.sequenceNumber == first.stamp.sequenceNumber);
    // The pattern moves, and the depth has measurements
    CHECK_FALSE(sameImage(first.images.at("rgb").image, second.images.at("rgb").image));
    CHECK_FALSE(sameImage(first.images.at("depth").image, second.images.at("depth").image));
    CHECK(cv::countNonZero(first.images.at("depth").image) == 64 * 48);
}

TEST_CASE("dr_camera_fake validates its parameters", "[camera][device]")
{
    const auto opens = [](const dinrail::Parameters& options) {
        dinrail::Device device;
        return device.open(options);
    };

    CHECK(opens(cameraParameters()));
    CHECK_FALSE(opens(cameraParameters(0, 6)));
    CHECK_FALSE(opens(cameraParameters(8, -1)));

    dinrail::Parameters options = cameraParameters();
    options.addGroup("images").addGroup("gray").put("format", "gray8");
    CHECK_FALSE(opens(options));

    options = cameraParameters();
    options.addGroup("images").addGroup("a").put("width", 0);
    CHECK_FALSE(opens(options));
}

TEST_CASE("dr_camera_fake supports images with different sizes", "[camera][device]")
{
    dinrail::Parameters options = cameraParameters(8, 6);
    dinrail::Parameters& images = options.addGroup("images");
    images.addGroup("small").put("format", "bgr8");
    dinrail::Parameters& large = images.addGroup("large");
    large.put("format", "bgr8");
    large.put("width", 16);
    large.put("height", 12);
    dinrail::Device device;
    REQUIRE(device.open(options));
    dinrail::IMultipleImages* camera = nullptr;
    REQUIRE(device.view(camera));
    dinrail::IMultipleImagesSimulation* simulation = nullptr;
    REQUIRE(device.view(simulation));

    dinrail::MultipleImagesData data;
    REQUIRE(camera->getImages(data).ok());
    CHECK(data.images.at("small").image.size() == cv::Size(8, 6));
    CHECK(data.images.at("large").image.size() == cv::Size(16, 12));

    dinrail::CameraIntrinsics intrinsics;
    REQUIRE(camera->getImageIntrinsics("large", intrinsics).ok());
    CHECK(intrinsics.cameraMatrix(0, 2) == 8.0);

    // The size of each image is the one of its configuration
    dinrail::MultipleImagesData set;
    set.images["large"].image = cv::Mat(6, 8, CV_8UC3);
    set.images["large"].status = dinrail::ImageState::VALID;
    CHECK(simulation->setImages(set).code() == dinrail::StatusCode::InvalidArgument);
}
