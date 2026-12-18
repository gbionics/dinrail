// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_SIMULATED_CAMERA_H
#define DINRAIL_SIMULATED_CAMERA_H

#include "DrCameraFakeYarp.h"

#include <dinrail/IMultipleImages.h>

#include <yarp/dev/Drivers.h>
#include <yarp/dev/PolyDriver.h>
#include <yarp/os/Property.h>

#include <catch2/catch_test_macros.hpp>

#include <opencv2/core.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <vector>

namespace mock
{

// The YARP wrapper of dr_camera_fake, registered with another name to be opened in the tests
class TestCameraYarp : public DrCameraFakeYarp
{
public:
    bool open(yarp::os::Searchable& config) override
    {
        yarp::os::Property property;
        property.fromString(config.toString());
        property.put("device", "dr_camera_fake");
        return DrCameraFakeYarp::open(property);
    }
};

// A dr_camera_fake with an rgb and a depth image, whose images and calibration are set through
// its simulation interface.
class SimulatedCamera
{
public:
    SimulatedCamera(int width, int height, bool testPattern = false)
        : m_width(width)
        , m_height(height)
    {
        using namespace std::chrono_literals;

        static const bool registered = [] {
            yarp::dev::Drivers::factory().add(
                new yarp::dev::DriverCreatorOf<TestCameraYarp>("test_dr_camera_fake", "", ""));
            return true;
        }();
        (void)registered;

        yarp::os::Property config;
        config.fromString("(images (rgb (format bgr8)) (depth (format depth16)))");
        config.put("device", "test_dr_camera_fake");
        config.put("test_pattern", yarp::os::Value::makeValue(testPattern ? "true" : "false"));
        config.put("width", width);
        config.put("height", height);
        REQUIRE(m_driver.open(config));
        TestCameraYarp* wrapper = nullptr;
        REQUIRE(m_driver.view(wrapper));
        REQUIRE(wrapper->device().view(m_simulation));
        REQUIRE(m_simulation != nullptr);

        dinrail::CameraIntrinsics intrinsics;
        intrinsics.cameraMatrix = cv::Matx33d(50, 0, 32, 0, 60, 24, 0, 0, 1);
        intrinsics.distortionModel = "plumb_bob";
        intrinsics.distortionCoefficients = std::vector<double>{0.1, 0.01, 0.0, 0.0, 0.0};
        REQUIRE(m_simulation->setImageIntrinsics("rgb", intrinsics).ok());
        REQUIRE(m_simulation->setImageIntrinsics("depth", intrinsics).ok());
        REQUIRE(
            m_simulation->setImagesFrameNames({{"rgb", "rgb_optical"}, {"depth", "depth_optical"}})
                .ok());
        dinrail::ImagesExtrinsics extrinsics;
        extrinsics.stamp = {5ns, 7};
        extrinsics.transforms["rgb"] = cv::Matx44d::eye();
        extrinsics.transforms["rgb"](0, 3) = 0.1;
        extrinsics.transforms["depth"] = cv::Matx44d::eye();
        REQUIRE(m_simulation->setImagesExtrinsics("base", extrinsics).ok());

        acquire(1000ns, 0);
    }

    // Set the next images, with a color that depends on the sequence number
    void acquire(std::chrono::nanoseconds time,
                 int sequence,
                 dinrail::ImageState depthState = dinrail::ImageState::VALID)
    {
        dinrail::MultipleImagesData data;
        data.stamp = {time, sequence};

        dinrail::ImageSample& rgb = data.images["rgb"];
        rgb.image = cv::Mat(m_height, m_width, CV_8UC3, cv::Scalar((10 + sequence) % 200, 20, 30));
        rgb.status = dinrail::ImageState::VALID;
        rgb.stamp = data.stamp;

        dinrail::ImageSample& depth = data.images["depth"];
        depth.status = depthState;
        depth.stamp = data.stamp;
        if (depthState != dinrail::ImageState::MISSING)
        {
            if (m_depthGenerator)
            {
                depth.image = m_depthGenerator(sequence);
            } else
            {
                depth.image = cv::Mat(m_height, m_width, CV_16UC1);
                for (int row = 0; row < m_height; ++row)
                {
                    for (int col = 0; col < m_width; ++col)
                    {
                        // Some pixels have no measurement.
                        depth.image.at<std::uint16_t>(row, col)
                            = col % 5 == 0 ? 0 : static_cast<std::uint16_t>(1000 + col + 100 * row);
                    }
                }
            }
            std::lock_guard<std::mutex> lock(m_mutex);
            m_depth = depth.image.clone();
        }
        REQUIRE(m_simulation->setImages(data).ok());
    }

    // Replace the depth image with the one of the generator, that depends on the sequence number
    void setDepthGenerator(std::function<cv::Mat(int)> generator)
    {
        m_depthGenerator = std::move(generator);
    }

    cv::Mat depthImage()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_depth.clone();
    }

    yarp::dev::PolyDriver& driver()
    {
        return m_driver;
    }

private:
    int m_width;
    int m_height;
    yarp::dev::PolyDriver m_driver;
    dinrail::IMultipleImagesSimulation* m_simulation{nullptr};
    std::mutex m_mutex;
    cv::Mat m_depth;
    std::function<cv::Mat(int)> m_depthGenerator;
};

} // namespace mock

#endif // DINRAIL_SIMULATED_CAMERA_H
