// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "ImageStreamTransform.h"

#include <opencv2/imgproc.hpp>

#include <cmath>
#include <cstdint>

namespace dinrail::multipleimages_livekit
{

std::optional<ImageStreamTransform>
ImageStreamTransform::compute(cv::Size nativeSize, int width, int height)
{
    if (nativeSize.width <= 0 || nativeSize.height <= 0 || width < 0 || height < 0
        || (width == 0) != (height == 0) || width > nativeSize.width || height > nativeSize.height)
    {
        return std::nullopt;
    }

    ImageStreamTransform transform;
    transform.m_nativeSize = nativeSize;
    if (width == 0)
    {
        transform.m_crop = cv::Rect(0, 0, nativeSize.width, nativeSize.height);
        transform.m_size = nativeSize;
        return transform;
    }

    const std::int64_t nativeCross = std::int64_t{nativeSize.width} * height;
    const std::int64_t requestedCross = std::int64_t{nativeSize.height} * width;
    int cropWidth = nativeSize.width;
    int cropHeight = nativeSize.height;
    if (nativeCross > requestedCross)
    {
        cropWidth = static_cast<int>(
            std::llround(static_cast<double>(nativeSize.height) * width / height));
    } else if (nativeCross < requestedCross)
    {
        cropHeight = static_cast<int>(
            std::llround(static_cast<double>(nativeSize.width) * height / width));
    }
    transform.m_crop = cv::Rect((nativeSize.width - cropWidth) / 2,
                                (nativeSize.height - cropHeight) / 2,
                                cropWidth,
                                cropHeight);
    transform.m_size = cv::Size(width, height);
    return transform;
}

bool ImageStreamTransform::apply(const cv::Mat& input, cv::Mat& output, bool nearest) const
{
    if (input.size() != m_nativeSize)
    {
        return false;
    }
    const cv::Mat region = input(m_crop);
    if (m_size == m_crop.size())
    {
        region.copyTo(output);
    } else
    {
        cv::resize(region, output, m_size, 0, 0, nearest ? cv::INTER_NEAREST : cv::INTER_AREA);
    }
    return true;
}

CameraIntrinsics ImageStreamTransform::transformIntrinsics(const CameraIntrinsics& intrinsics) const
{
    const double scaleX = static_cast<double>(m_size.width) / m_crop.width;
    const double scaleY = static_cast<double>(m_size.height) / m_crop.height;

    CameraIntrinsics transformed = intrinsics;
    cv::Matx33d& k = transformed.cameraMatrix;
    k(0, 0) *= scaleX;
    k(0, 1) *= scaleX;
    k(1, 1) *= scaleY;
    k(0, 2) = (intrinsics.cameraMatrix(0, 2) + 0.5 - m_crop.x) * scaleX - 0.5;
    k(1, 2) = (intrinsics.cameraMatrix(1, 2) + 0.5 - m_crop.y) * scaleY - 0.5;
    return transformed;
}

} // namespace dinrail::multipleimages_livekit
