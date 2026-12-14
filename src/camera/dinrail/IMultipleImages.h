// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_IMULTIPLEIMAGES_H
#define DINRAIL_IMULTIPLEIMAGES_H

#include <dinrail/IPreciselyTimed.h>
#include <dinrail/Status.h>

#include <opencv2/core/mat.hpp>
#include <opencv2/core/matx.hpp>

#include <algorithm>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace dinrail
{

/**
 * @brief Predefined formats for the images of IMultipleImages.
 *
 * Devices are not limited to these formats, but images in these formats should always follow
 * the layout described here, so that consumers can rely on it. The formats are described in
 * terms of the type of the `cv::Mat` that stores them, see imageFormatToOpenCVType().
 */
enum class ImageFormat
{
    /**
     * @brief 8-bit BGR image (`CV_8UC3`).
     *
     * Each pixel has three 8-bit channels, stored in the order blue, green, red, which is the
     * default order of OpenCV (for example in `cv::imshow` and `cv::imwrite`).
     */
    BGR8,

    /**
     * @brief 8-bit BGRA image (`CV_8UC4`).
     *
     * Each pixel has four 8-bit channels, stored in the order blue, green, red, alpha, which is
     * the default order of OpenCV. The alpha channel is not premultiplied, and the value 255
     * means fully opaque.
     */
    BGRA8,

    /**
     * @brief 16-bit depth image (`CV_16UC1`).
     *
     * Each pixel is an unsigned 16-bit integer containing the distance along the optical axis
     * of the camera (i.e. the z coordinate in the camera optical frame) in millimetres. The
     * value 0 means that no measurement is available for the pixel.
     */
    DEPTH16,
};

/**
 * @brief Get the type of the `cv::Mat` used to store an image in a predefined format.
 * @param format The image format.
 * @return The OpenCV type, to be used for example in `cv::Mat::create`.
 */
constexpr int imageFormatToOpenCVType(ImageFormat format)
{
    switch (format)
    {
    case ImageFormat::BGR8:
        return CV_8UC3;
    case ImageFormat::BGRA8:
        return CV_8UC4;
    case ImageFormat::DEPTH16:
        return CV_16UC1;
    }
    return -1;
}

/**
 * @brief Check if an image has the type of a predefined format.
 *
 * As the channel order and the unit of measure are not stored in a `cv::Mat`, this only checks
 * the type of the image, i.e. its depth and number of channels.
 *
 * @param image The image to check.
 * @param format The format.
 * @return true if the type of @p image is the one used by @p format, false otherwise.
 */
inline bool hasImageFormat(const cv::Mat& image, ImageFormat format)
{
    return image.type() == imageFormatToOpenCVType(format);
}

/**
 * @brief State of an image of a set of images.
 */
enum class ImageState
{
    /**
     * The image is available and synchronized with the other valid images of the set, so its
     * stamp is the same as the stamp of the set.
     */
    VALID,

    /**
     * The image is available, but it is not synchronized with the set (for example because it
     * arrived late): its content can be used, but its stamp can be different from the one of
     * the set.
     */
    NOT_SYNCHRONIZED,

    /**
     * The image did not arrive on time and it is not available: its content and its stamp are
     * unspecified and must not be used.
     */
    MISSING,
};

/**
 * @brief Status of an image of a set of images.
 *
 * It wraps an ImageState, and it can be used in a condition, that is true only if the state is
 * ImageState::VALID, i.e. if the image is available and synchronized with the set:
 *
 * ~~~cpp
 * if (sample.status)
 * {
 *     // sample.image is synchronized with the other valid images of the set
 * }
 * if (sample.status.state() == ImageState::NOT_SYNCHRONIZED)
 * {
 *     // sample.image can be used, but sample.stamp is different from the one of the set
 * }
 * ~~~
 *
 * The wrapper is needed because a scoped enumeration cannot be converted to `bool`, not even
 * explicitly in a condition.
 */
class ImageStatus
{
public:
    /**
     * @brief Construct a status with state ImageState::MISSING.
     */
    constexpr ImageStatus() = default;

    /**
     * @brief Construct a status from its state.
     */
    constexpr ImageStatus(ImageState state)
        : m_state(state)
    {
    }

    /**
     * @brief Get the state.
     */
    constexpr ImageState state() const
    {
        return m_state;
    }

    /**
     * @brief Check if the image is available and synchronized with the set.
     * @return true if the state is ImageState::VALID, false otherwise.
     */
    constexpr explicit operator bool() const
    {
        return m_state == ImageState::VALID;
    }

    friend constexpr bool operator==(ImageStatus, ImageStatus) = default;

private:
    ImageState m_state{ImageState::MISSING};
};

/**
 * @brief An image of a set of images, with its status and its timestamp.
 */
struct ImageSample
{
    /**
     * @brief The image.
     *
     * Its content can be used only if the status is not ImageState::MISSING. Otherwise, the
     * content is unspecified (for example, it can be empty or contain an older image), but the
     * memory of the `cv::Mat` is kept to be reused by the following calls.
     */
    cv::Mat image;

    /**
     * @brief Status of the image.
     *
     * An image that did not arrive on time cannot be considered synchronized with the other
     * images of the set.
     */
    ImageStatus status;

    /**
     * @brief Timestamp of this image.
     *
     * If the status is ImageState::VALID, it is by construction the same as
     * MultipleImagesData::stamp. If the status is ImageState::NOT_SYNCHRONIZED, it can be
     * different. It is unspecified if the status is ImageState::MISSING.
     */
    Stamp stamp;
};

/**
 * @brief A set of synchronized images, indexed by image name.
 */
struct MultipleImagesData
{
    /**
     * @brief Timestamp shared by all the valid images.
     *
     * The valid images (see ImageState::VALID) are considered synchronized, i.e. acquired at the
     * same time, and for this reason they share this timestamp, that is also the `stamp` of
     * each one of them. Use toSeconds() to convert it to a timestamp in seconds, for example to
     * compare it with the one of other sensors.
     */
    Stamp stamp;

    /**
     * @brief The images, indexed by image name.
     */
    std::unordered_map<std::string, ImageSample> images;

    /**
     * @brief Check if all the images are valid.
     * @return true if all the images are valid (also if there are no images), false otherwise.
     */
    bool allImagesValid() const
    {
        return std::all_of(images.begin(), images.end(), [](const auto& entry) {
            return static_cast<bool>(entry.second.status);
        });
    }
};

/**
 * @brief Extrinsic parameters of a set of images with respect to a reference frame.
 *
 * The extrinsics of an image `I` are expressed as the homogeneous transform \f${}^{F}H_{I}\f$
 * that maps points expressed in the optical frame of the camera acquiring the image to points
 * expressed in the reference frame `F`. The translation part is in metres.
 */
struct ImagesExtrinsics
{
    /**
     * @brief Timestamp of the extrinsics.
     *
     * As the extrinsics can change over time (for example if the camera is mounted on a moving
     * part of the robot), they have their own timestamp. Whenever possible, it is the same as the
     * one of the last set of images returned by IMultipleImages::getImages(), so that images and
     * extrinsics can be matched.
     */
    Stamp stamp;

    /**
     * @brief The homogeneous transform of each image, indexed by image name.
     */
    std::unordered_map<std::string, cv::Matx44d> transforms;
};

/**
 * @brief Intrinsic parameters of the camera that acquires an image.
 */
struct CameraIntrinsics
{
    /**
     * @brief Camera matrix, i.e. `[fx 0 cx; 0 fy cy; 0 0 1]`, with focal lengths and principal
     * point expressed in pixels.
     *
     * The size of the image is not part of the intrinsics, as it is the size of the `cv::Mat`
     * returned by IMultipleImages::getImages().
     */
    cv::Matx33d cameraMatrix{cv::Matx33d::eye()};

    /**
     * @brief Name of the distortion model,
     *
     * If not set, the image is considered undistorted.
     */
    std::optional<std::string> distortionModel;

    /**
     * @brief Distortion coefficients, ordered as in OpenCV (for example `[k1, k2, p1, p2, k3]`
     * for the `plumb_bob` model).
     *
     * If not set, the image is considered undistorted.
     */
    std::optional<std::vector<double>> distortionCoefficients;

    /**
     * @brief Check if the camera has distortion parameters set.
     * @return true if both the distortion model and coefficients are set, false otherwise.
     */
    bool hasDistortion() const
    {
        return distortionModel.has_value() && distortionCoefficients.has_value();
    }
};

/**
 * @brief Read-only interface for devices that provide multiple synchronized images.
 *
 * Each image is identified by a name, unique within the device. All the valid images
 * returned by a single call to getImages() are synchronized, and share the same timestamp.
 *
 * The images should use the predefined formats described by ImageFormat whenever possible, so
 * that consumers can rely on a known layout (BGR, BGRA, or depth in millimetres).
 *
 * This interface is part of the `dinrail-camera` library, that is only built if dinrail is
 * compiled with the `DINRAIL_USES_OPENCV` CMake option set to `ON`.
 */
class IMultipleImages
{
public:
    /**
     * @brief Virtual destructor.
     */
    virtual ~IMultipleImages();

    /**
     * @brief Get the names of all the images provided by the device.
     * @param imageNames Output vector receiving the image names. Any previous content is
     * replaced.
     * @return The outcome of the operation.
     */
    virtual Status getImageNames(std::vector<std::string>& imageNames) = 0;

    /**
     * @brief Get the last set of synchronized images, together with their timestamp.
     *
     * After a successful call, `data.images` contains exactly one entry for each image name
     * returned by getImageNames(), that can be accessed by name. The entries of `data.images`
     * that do not correspond to any image of the device are removed.
     *
     * If an image of the set did not arrive on time, the call is still successful, but the
     * `status` of its entry is not ImageState::VALID: it is ImageState::MISSING if the image is
     * not available, and its content must not be used, or ImageState::NOT_SYNCHRONIZED if the
     * image is available but it is not synchronized with the set, and its `stamp` can be
     * different from `data.stamp`. The timestamp in `data.stamp` is the one of the valid
     * images, that is also the `stamp` of each one of them. Use
     * MultipleImagesData::allImagesValid() to check if the whole set is valid.
     *
     * To avoid memory allocations, the same @p data object can be passed to successive calls:
     * for each available image, the existing `cv::Mat` of `data.images` is reused, and the
     * pixels are copied in the memory that it already owns if its size and type already match
     * the image ones, as done by `cv::Mat::copyTo`. Memory is allocated only for the entries
     * that are missing, or that do not match the size and type of the image. The memory of the
     * images that are not available is left untouched, so that it can be reused when they
     * become available again. The `cv::Mat` objects in `data.images` must therefore own their
     * memory: the implementation never modifies the pixels of images that it does not own, and
     * it does not share its internal buffers with the caller.
     *
     * @param data Output object receiving the timestamp and the images.
     * @return The outcome of the operation.
     */
    virtual Status getImages(MultipleImagesData& data) = 0;

    /**
     * @brief Get the intrinsic parameters of the camera that acquires a given image.
     * @param imageName Name of the image.
     * @param intrinsics Output variable receiving the intrinsic parameters.
     * @return The outcome of the operation. `StatusCode::NotFound` if no image named
     * @p imageName exists.
     */
    virtual Status
    getImageIntrinsics(const std::string& imageName, CameraIntrinsics& intrinsics) = 0;

    /**
     * @brief Get the names of the frames of all the images.
     *
     * The frame of an image is the optical frame of the camera acquiring the image.
     * This is the frame in which the extrinsics
     * returned by getImagesExtrinsics() are expressed, and the one that is always known to
     * getImagesExtrinsics() as reference frame, for which the extrinsics of the image is the
     * identity transform.
     *
     * After a successful call, @p frameNames contains exactly one entry for each image name
     * returned by getImageNames(), that can be accessed by name. The entries of @p frameNames
     * that do not correspond to any image of the device are removed. The strings already present
     * in @p frameNames are reused, so the same object can be passed to successive calls to avoid
     * memory allocations if their capacity is enough.
     *
     * @param frameNames Output map receiving the frame name of each image, indexed by image
     * name.
     * @return The outcome of the operation.
     */
    virtual Status
    getImagesFrameNames(std::unordered_map<std::string, std::string>& frameNames) = 0;

    /**
     * @brief Get the extrinsic parameters of all the images with respect to a given frame.
     *
     * The extrinsics of an image `I` are expressed as the homogeneous transform
     * \f${}^{F}H_{I}\f$ that maps points expressed in the optical frame of the camera acquiring
     * the image whose name is returned by getImagesFrameNames()) to points expressed in the frame
     * `F` named @p referenceFrameName. The translation part is in metres.
     *
     * After a successful call, `extrinsics.transforms` contains exactly one entry for each image
     * name returned by getImageNames(), that can be accessed by name. The entries that do not
     * correspond to any image of the device are removed. As cv::Matx44d has a fixed size, no
     * memory is allocated for the entries that are already present, so the same
     * @p extrinsics object can be passed to successive calls to avoid memory allocations.
     *
     * @param referenceFrameName Name of the frame with respect to which the extrinsics are
     * obtained.
     * @param extrinsics Output object receiving the timestamp and the transform of each image.
     * @return The outcome of the operation. `StatusCode::NotFound` if no frame named
     * @p referenceFrameName exists.
     */
    virtual Status
    getImagesExtrinsics(const std::string& referenceFrameName, ImagesExtrinsics& extrinsics) = 0;
};

/**
 * @brief Simulation interface used to provide synchronized images.
 *
 * This interface is intended for simulators driving a fake device that implements
 * `IMultipleImages`.
 */
class IMultipleImagesSimulation
{
public:
    /**
     * @brief Virtual destructor.
     */
    virtual ~IMultipleImagesSimulation();

    /**
     * @brief Set the simulated synchronized images and their timestamp.
     *
     * @param data The timestamp and images to report.
     * @return The outcome of the operation.
     */
    virtual Status setImages(const MultipleImagesData& data) = 0;

    /**
     * @brief Set the simulated intrinsic parameters of the camera that acquires a given image.
     *
     * @param imageName Name of the image.
     * @param intrinsics The intrinsic parameters to report for the image.
     * @return The outcome of the operation. `StatusCode::NotFound` if no image named
     * @p imageName exists.
     */
    virtual Status
    setImageIntrinsics(const std::string& imageName, const CameraIntrinsics& intrinsics) = 0;

    /**
     * @brief Set the simulated names of the frames of the images.
     *
     * After a successful call, `IMultipleImages::getImagesFrameNames()` reports @p frameNames.
     *
     * @param frameNames Frame name of each image, indexed by image name.
     * @return The outcome of the operation. `StatusCode::NotFound` if @p frameNames contains an
     * image name that does not exist.
     */
    virtual Status
    setImagesFrameNames(const std::unordered_map<std::string, std::string>& frameNames) = 0;

    /**
     * @brief Set the simulated extrinsic parameters of the images with respect to a given frame.
     *
     * After a successful call, `IMultipleImages::getImagesExtrinsics()` reports @p extrinsics
     * when called with @p referenceFrameName.
     *
     * @param referenceFrameName Name of the frame with respect to which the extrinsics are
     * expressed.
     * @param extrinsics The timestamp and the homogeneous transform of each image to report. Use
     * the stamp passed to setImages() to simulate extrinsics that are synchronized with the last
     * images.
     * @return The outcome of the operation. `StatusCode::NotFound` if `extrinsics.transforms`
     * contains an image name that does not exist.
     */
    virtual Status setImagesExtrinsics(const std::string& referenceFrameName,
                                       const ImagesExtrinsics& extrinsics) = 0;
};

} // namespace dinrail

#endif // DINRAIL_IMULTIPLEIMAGES_H
