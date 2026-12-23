// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "DrCameraFake.h"

#include <dinrail/Parameters.h>

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dinrail
{

namespace
{

Status deviceNotOpenStatus()
{
    return Status{StatusCode::FailedPrecondition};
}

// Read a parameter that is optional, but must have the right type if it is present
template <class T> bool readParameter(const Parameters& config, const char* key, T& value)
{
    return !config.check(key) || config.getParameter(key, value);
}

bool parseFormat(const std::string& text, ImageFormat& format)
{
    if (text == "bgr8")
    {
        format = ImageFormat::BGR8;
    } else if (text == "bgra8")
    {
        format = ImageFormat::BGRA8;
    } else if (text == "depth16")
    {
        format = ImageFormat::DEPTH16;
    } else
    {
        return false;
    }
    return true;
}

} // namespace

bool DrCameraFake::open(const Parameters& config)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_opened = false;

    int defaultWidth = 640;
    int defaultHeight = 480;
    bool testPattern = false;
    if (!readParameter(config, "width", defaultWidth)
        || !readParameter(config, "height", defaultHeight)
        || !readParameter(config, "test_pattern", testPattern) || defaultWidth <= 0
        || defaultHeight <= 0)
    {
        return false;
    }

    // The images are described in the group "images", with a subgroup for each of them
    struct ImageSpec
    {
        std::string name;
        std::string format{"bgr8"};
        int width{0};
        int height{0};
    };
    std::vector<ImageSpec> specs;
    const std::vector<std::string> groups = config.getGroupKeys();
    if (std::find(groups.begin(), groups.end(), "images") != groups.end())
    {
        const Parameters& imageGroups = config.findGroup("images");
        for (const std::string& name : imageGroups.getGroupKeys())
        {
            const Parameters& group = imageGroups.findGroup(name);
            ImageSpec spec{name, "bgr8", defaultWidth, defaultHeight};
            if (!readParameter(group, "format", spec.format)
                || !readParameter(group, "width", spec.width)
                || !readParameter(group, "height", spec.height))
            {
                return false;
            }
            specs.push_back(std::move(spec));
        }
    } else
    {
        specs = {{"rgb", "bgr8", defaultWidth, defaultHeight},
                 {"depth", "depth16", defaultWidth, defaultHeight}};
    }
    if (specs.empty())
    {
        return false;
    }

    std::vector<std::string> names;
    std::map<std::string, Image> images;
    for (const ImageSpec& spec : specs)
    {
        Image image;
        if (spec.name.empty() || spec.width <= 0 || spec.height <= 0
            || !parseFormat(spec.format, image.format))
        {
            return false;
        }
        image.width = spec.width;
        image.height = spec.height;
        image.sample.image = cv::Mat(spec.height,
                                     spec.width,
                                     imageFormatToOpenCVType(image.format),
                                     cv::Scalar::all(0));
        image.sample.status = ImageState::VALID;
        const double focalLength = 0.5 * spec.width / std::tan(std::numbers::pi / 6.0);
        image.intrinsics.cameraMatrix = cv::Matx33d(focalLength,
                                                    0,
                                                    spec.width / 2.0,
                                                    0,
                                                    focalLength,
                                                    spec.height / 2.0,
                                                    0,
                                                    0,
                                                    1);
        image.frameName = spec.name + "_optical_frame";
        names.push_back(spec.name);
        images.emplace(spec.name, std::move(image));
    }

    m_testPattern = testPattern;
    m_names = std::move(names);
    m_images = std::move(images);
    m_stamp = Stamp{};
    m_extrinsics.clear();
    m_openTime = std::chrono::steady_clock::now();
    m_opened = true;
    return true;
}

bool DrCameraFake::close()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_opened = false;
    return true;
}

void DrCameraFake::generateTestPattern()
{
    m_stamp = Stamp{std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now() - m_openTime),
                    m_stamp.sequenceNumber + 1};
    const int sequence = m_stamp.sequenceNumber;

    // Bars in the usual order of a TV test pattern, in BGR
    static const cv::Scalar bars[] = {{255, 255, 255},
                                      {0, 255, 255},
                                      {255, 255, 0},
                                      {0, 255, 0},
                                      {255, 0, 255},
                                      {0, 0, 255},
                                      {255, 0, 0},
                                      {0, 0, 0}};
    for (auto& [name, image] : m_images)
    {
        const int width = image.width;
        const int height = image.height;
        const int markerWidth = std::max(2, width / 16);
        const int markerColumn = (sequence * 8) % width;

        if (image.format == ImageFormat::DEPTH16)
        {
            // Depth in millimetres, growing from left to right, with a closer moving block
            image.sample.image.create(height, width, CV_16UC1);
            for (int row = 0; row < height; ++row)
            {
                auto* pixels = image.sample.image.ptr<std::uint16_t>(row);
                for (int col = 0; col < width; ++col)
                {
                    const bool inMarker = col >= markerColumn && col < markerColumn + markerWidth;
                    pixels[col] = inMarker ? 500
                                           : static_cast<std::uint16_t>(1000 + col * 3000 / width);
                }
            }
        } else
        {
            cv::Mat color(height, width, CV_8UC3);
            for (int i = 0; i < 8; ++i)
            {
                const int begin = i * width / 8;
                const int end = (i + 1) * width / 8;
                cv::rectangle(color, cv::Rect(begin, 0, end - begin, height), bars[i], cv::FILLED);
            }
            cv::rectangle(color,
                          cv::Rect(markerColumn, 0, markerWidth, height),
                          cv::Scalar(128, 128, 128),
                          cv::FILLED);
            cv::putText(color,
                        "#" + std::to_string(sequence),
                        cv::Point(width / 16, height / 2),
                        cv::FONT_HERSHEY_SIMPLEX,
                        std::max(0.5, height / 240.0),
                        cv::Scalar(128, 128, 128),
                        2);
            if (image.format == ImageFormat::BGR8)
            {
                color.copyTo(image.sample.image);
            } else
            {
                cv::cvtColor(color, image.sample.image, cv::COLOR_BGR2BGRA);
            }
        }
        image.sample.status = ImageState::VALID;
        image.sample.stamp = m_stamp;
    }
}

Status DrCameraFake::getImageNames(std::vector<std::string>& imageNames)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_opened)
    {
        return deviceNotOpenStatus();
    }
    imageNames = m_names;
    return OkStatus();
}

Status DrCameraFake::getImages(MultipleImagesData& data)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_opened)
    {
        return deviceNotOpenStatus();
    }
    if (m_testPattern)
    {
        generateTestPattern();
    }

    data.stamp = m_stamp;
    std::erase_if(data.images, [this](const auto& entry) {
        return m_images.find(entry.first) == m_images.end();
    });
    for (const std::string& name : m_names)
    {
        const ImageSample& source = m_images.at(name).sample;
        ImageSample& output = data.images[name];
        // The pixels of an image that is not available are not used, so they are not copied.
        if (source.status.state() != ImageState::MISSING)
        {
            source.image.copyTo(output.image);
        }
        output.status = source.status;
        output.stamp = source.stamp;
    }
    return OkStatus();
}

Status DrCameraFake::getImageIntrinsics(const std::string& imageName, CameraIntrinsics& intrinsics)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_opened)
    {
        return deviceNotOpenStatus();
    }
    const auto image = m_images.find(imageName);
    if (image == m_images.end())
    {
        return Status{StatusCode::NotFound};
    }
    intrinsics = image->second.intrinsics;
    return OkStatus();
}

Status DrCameraFake::getImagesFrameNames(std::unordered_map<std::string, std::string>& frameNames)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_opened)
    {
        return deviceNotOpenStatus();
    }
    std::erase_if(frameNames, [this](const auto& entry) {
        return m_images.find(entry.first) == m_images.end();
    });
    for (const auto& [name, image] : m_images)
    {
        frameNames[name].assign(image.frameName);
    }
    return OkStatus();
}

Status DrCameraFake::getImagesExtrinsics(const std::string& referenceFrameName,
                                         ImagesExtrinsics& extrinsics)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_opened)
    {
        return deviceNotOpenStatus();
    }

    const auto simulated = m_extrinsics.find(referenceFrameName);
    const bool isImageFrame = std::any_of(m_images.begin(), m_images.end(), [&](const auto& entry) {
        return entry.second.frameName == referenceFrameName;
    });
    if (simulated == m_extrinsics.end() && !isImageFrame)
    {
        return Status{StatusCode::NotFound};
    }

    // Without simulated extrinsics, all the cameras are in the same position
    extrinsics.stamp = simulated != m_extrinsics.end() ? simulated->second.stamp : m_stamp;
    std::erase_if(extrinsics.transforms, [this](const auto& entry) {
        return m_images.find(entry.first) == m_images.end();
    });
    for (const auto& [name, image] : m_images)
    {
        extrinsics.transforms[name] = simulated != m_extrinsics.end()
                                          ? simulated->second.transforms.at(name)
                                          : cv::Matx44d::eye();
    }
    return OkStatus();
}

Status DrCameraFake::setImages(const MultipleImagesData& data)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_opened)
    {
        return deviceNotOpenStatus();
    }

    // Nothing is changed if any of the images is not valid
    for (const auto& [name, sample] : data.images)
    {
        const auto image = m_images.find(name);
        if (image == m_images.end())
        {
            return Status{StatusCode::NotFound};
        }
        if (sample.status.state() != ImageState::MISSING
            && (!hasImageFormat(sample.image, image->second.format)
                || sample.image.cols != image->second.width
                || sample.image.rows != image->second.height))
        {
            return Status{StatusCode::InvalidArgument};
        }
    }

    for (const auto& [name, sample] : data.images)
    {
        ImageSample& stored = m_images.at(name).sample;
        if (sample.status.state() != ImageState::MISSING)
        {
            sample.image.copyTo(stored.image);
        }
        stored.status = sample.status;
        stored.stamp = sample.stamp;
    }
    m_stamp = data.stamp;
    return OkStatus();
}

Status
DrCameraFake::setImageIntrinsics(const std::string& imageName, const CameraIntrinsics& intrinsics)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_opened)
    {
        return deviceNotOpenStatus();
    }
    const auto image = m_images.find(imageName);
    if (image == m_images.end())
    {
        return Status{StatusCode::NotFound};
    }
    image->second.intrinsics = intrinsics;
    return OkStatus();
}

Status
DrCameraFake::setImagesFrameNames(const std::unordered_map<std::string, std::string>& frameNames)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_opened)
    {
        return deviceNotOpenStatus();
    }
    for (const auto& entry : frameNames)
    {
        if (m_images.find(entry.first) == m_images.end())
        {
            return Status{StatusCode::NotFound};
        }
    }
    for (const auto& [name, frameName] : frameNames)
    {
        m_images.at(name).frameName = frameName;
    }
    return OkStatus();
}

Status DrCameraFake::setImagesExtrinsics(const std::string& referenceFrameName,
                                         const ImagesExtrinsics& extrinsics)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_opened)
    {
        return deviceNotOpenStatus();
    }
    for (const auto& entry : extrinsics.transforms)
    {
        if (m_images.find(entry.first) == m_images.end())
        {
            return Status{StatusCode::NotFound};
        }
    }

    // The images that are not listed have the identity transform
    ImagesExtrinsics stored;
    stored.stamp = extrinsics.stamp;
    for (const auto& [name, image] : m_images)
    {
        const auto transform = extrinsics.transforms.find(name);
        stored.transforms[name] = transform != extrinsics.transforms.end() ? transform->second
                                                                           : cv::Matx44d::eye();
    }
    m_extrinsics[referenceFrameName] = std::move(stored);
    return OkStatus();
}

} // namespace dinrail
