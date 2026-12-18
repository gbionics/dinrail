// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_IMAGE_STREAM_TRANSFORM_H
#define DINRAIL_IMAGE_STREAM_TRANSFORM_H

#include <dinrail/IMultipleImages.h>

#include <opencv2/core/mat.hpp>
#include <opencv2/core/types.hpp>

#include <optional>

namespace dinrail::multipleimages_livekit
{

/**
 * @brief Centered crop and downscale that brings a native image to the size requested by a client.
 *
 * The aspect ratio of the image is preserved: the image is cropped symmetrically to the aspect
 * ratio of the requested size, and then resized. Upscaling is not supported.
 */
class ImageStreamTransform
{
public:
    /**
     * @brief Compute the transform for an image.
     * @param nativeSize Size of the image provided by the device.
     * @param width Requested width, 0 to keep the native size together with @p height.
     * @param height Requested height, 0 to keep the native size together with @p width.
     * @return The transform, or `std::nullopt` if the request is invalid: only one between width
     * and height is 0, one of them is negative, or the requested size is larger than the native
     * one.
     */
    static std::optional<ImageStreamTransform> compute(cv::Size nativeSize, int width, int height);

    cv::Size nativeSize() const
    {
        return m_nativeSize;
    }

    /** Size of the transformed image. */
    cv::Size size() const
    {
        return m_size;
    }

    /** Region of the native image that is kept. */
    cv::Rect crop() const
    {
        return m_crop;
    }

    /**
     * @brief Crop and resize an image, reusing the memory of @p output if it already matches.
     * @param nearest Use nearest neighbour interpolation, needed for depth images to avoid mixing
     * valid measurements with the value 0 that marks an invalid pixel.
     * @return false if @p input does not have the native size.
     */
    bool apply(const cv::Mat& input, cv::Mat& output, bool nearest) const;

    /**
     * @brief Intrinsics of the transformed image.
     *
     * The principal point is moved according to the crop and the scaling, using the convention of
     * `cv::resize` for the position of the pixel centers. Distortion parameters are unchanged,
     * as they are expressed in normalized coordinates.
     */
    CameraIntrinsics transformIntrinsics(const CameraIntrinsics& intrinsics) const;

private:
    cv::Size m_nativeSize;
    cv::Rect m_crop;
    cv::Size m_size;
};

} // namespace dinrail::multipleimages_livekit

#endif // DINRAIL_IMAGE_STREAM_TRANSFORM_H
