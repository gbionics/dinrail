// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include <dinrail/YarpMultipleImagesAdapters.h>

namespace dinrail
{

using MultipleImagesIdentityAdapter
    = InterfaceAdapter<dinrail::IMultipleImages, dinrail::IMultipleImages>;

Status MultipleImagesIdentityAdapter::getImageNames(std::vector<std::string>& imageNames)
{
    return source().getImageNames(imageNames);
}

Status MultipleImagesIdentityAdapter::getImages(MultipleImagesData& data)
{
    return source().getImages(data);
}

Status MultipleImagesIdentityAdapter::getImageIntrinsics(const std::string& imageName,
                                                         CameraIntrinsics& intrinsics)
{
    return source().getImageIntrinsics(imageName, intrinsics);
}

Status MultipleImagesIdentityAdapter::getImagesFrameNames(
    std::unordered_map<std::string, std::string>& frameNames)
{
    return source().getImagesFrameNames(frameNames);
}

Status MultipleImagesIdentityAdapter::getImagesExtrinsics(const std::string& referenceFrameName,
                                                          ImagesExtrinsics& extrinsics)
{
    return source().getImagesExtrinsics(referenceFrameName, extrinsics);
}

} // namespace dinrail
