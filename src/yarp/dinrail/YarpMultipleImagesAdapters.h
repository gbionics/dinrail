// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_YARPMULTIPLEIMAGESADAPTERS_H
#define DINRAIL_YARPMULTIPLEIMAGESADAPTERS_H

#include <dinrail/IMultipleImages.h>
#include <dinrail/InterfaceAdapter.h>

namespace dinrail
{

/**
 * @brief Identity adapter exposing a native dinrail::IMultipleImages through YARP.
 *
 * YARP does not provide an equivalent interface, so dinrail::IMultipleImages is exposed as-is by
 * YarpDeviceFromDinrail wrappers. It is only available if dinrail is built with
 * `DINRAIL_USES_OPENCV` set to `ON`.
 */
template <>
class InterfaceAdapter<dinrail::IMultipleImages, dinrail::IMultipleImages>
    : public InterfaceAdapterBase<dinrail::IMultipleImages, dinrail::IMultipleImages>
{
public:
    using InterfaceAdapterBase::InterfaceAdapterBase;
    Status getImageNames(std::vector<std::string>& imageNames) override;
    Status getImages(MultipleImagesData& data) override;
    Status getImageIntrinsics(const std::string& imageName, CameraIntrinsics& intrinsics) override;
    Status getImagesFrameNames(std::unordered_map<std::string, std::string>& frameNames) override;
    Status getImagesExtrinsics(const std::string& referenceFrameName,
                               ImagesExtrinsics& extrinsics) override;
};

} // namespace dinrail

#endif // DINRAIL_YARPMULTIPLEIMAGESADAPTERS_H
