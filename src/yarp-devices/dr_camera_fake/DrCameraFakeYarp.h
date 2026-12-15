// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_DRCAMERAFAKEYARP_H
#define DINRAIL_DRCAMERAFAKEYARP_H

#include <dinrail/YarpDeviceFromDinrail.h>
#include <dinrail/YarpMultipleImagesAdapters.h>

/**
 * @brief YARP wrapper of the dinrail `dr_camera_fake` device, that exposes
 * dinrail::IMultipleImages.
 *
 * It accepts the parameters of the native device, see its README. The simulation interface can
 * be obtained from `device()`.
 */
using DrCameraFakeYarp = dinrail::YarpDeviceFromDinrail<
    dinrail::InterfaceAdapter<dinrail::IMultipleImages, dinrail::IMultipleImages>>;

#endif
