// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_DRCAMERAFAKE_H
#define DINRAIL_DRCAMERAFAKE_H

#include <dinrail/IDevice.h>
#include <dinrail/IMultipleImages.h>

#include <chrono>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace dinrail
{

/**
 * @brief Fake camera providing multiple synchronized images, that can be driven by a simulator
 * or generate a test pattern.
 *
 * The images are not acquired by any thread: they stay unchanged, starting from black images,
 * until a simulator supplies new ones through IMultipleImagesSimulation, or, if `test_pattern` is
 * enabled, they are generated at each call to IMultipleImages::getImages().
 *
 * See the README of the device for the parameters.
 */
class DrCameraFake final : public IDevice, public IMultipleImages, public IMultipleImagesSimulation
{
public:
    DrCameraFake() = default;
    ~DrCameraFake() override = default;

    bool open(const Parameters& config) override;
    bool close() override;

    Status getImageNames(std::vector<std::string>& imageNames) override;
    Status getImages(MultipleImagesData& data) override;
    Status getImageIntrinsics(const std::string& imageName, CameraIntrinsics& intrinsics) override;
    Status getImagesFrameNames(std::unordered_map<std::string, std::string>& frameNames) override;
    Status getImagesExtrinsics(const std::string& referenceFrameName,
                               ImagesExtrinsics& extrinsics) override;

    Status setImages(const MultipleImagesData& data) override;
    Status
    setImageIntrinsics(const std::string& imageName, const CameraIntrinsics& intrinsics) override;
    Status
    setImagesFrameNames(const std::unordered_map<std::string, std::string>& frameNames) override;
    Status setImagesExtrinsics(const std::string& referenceFrameName,
                               const ImagesExtrinsics& extrinsics) override;

private:
    struct Image
    {
        ImageFormat format{ImageFormat::BGR8};
        int width{0};
        int height{0};
        ImageSample sample;
        CameraIntrinsics intrinsics;
        std::string frameName;
    };

    // Called with the mutex held
    void generateTestPattern();

    std::mutex m_mutex;
    bool m_opened{false};
    bool m_testPattern{false};
    std::vector<std::string> m_names;
    std::map<std::string, Image> m_images;
    Stamp m_stamp;
    std::map<std::string, ImagesExtrinsics> m_extrinsics;
    std::chrono::steady_clock::time_point m_openTime;
};

} // namespace dinrail

#endif // DINRAIL_DRCAMERAFAKE_H
