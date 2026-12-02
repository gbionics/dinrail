// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_I2DPROFILOMETER2DCONTROL_H
#define DINRAIL_I2DPROFILOMETER2DCONTROL_H

#include <dinrail/Status.h>

namespace dinrail
{

/** @brief Whether the sensor is acquiring profiles. */
enum class Profilometer2DAcquisitionState
{
    Stopped,
    Acquiring,
};

/**
 * @brief Optional acquisition control for a device implementing IProfilometer2D.
 *
 * Controls sensor acquisition, not network publication. For laser profilometers,
 * starting and stopping acquisition may also enable and disable the laser.
 * A successful start does not imply a new profile has been received.
 */
class IProfilometer2DControl
{
public:
    virtual ~IProfilometer2DControl();

    /**
     * @brief Start acquisition. Succeeds without changing state if already started.
     * @return The outcome of the operation.
     */
    virtual Status startAcquisition() = 0;

    /**
     * @brief Stop acquisition. Succeeds without changing state if already stopped.
     * @return The outcome of the operation.
     */
    virtual Status stopAcquisition() = 0;

    /**
     * @brief Get the current acquisition state.
     *
     * Devices without a hardware state query may report the last successfully set state.
     * @param state Output variable receiving the acquisition state.
     * @return The outcome of the operation. On failure, @p state is unchanged.
     */
    virtual Status getAcquisitionState(Profilometer2DAcquisitionState& state) = 0;
};

} // namespace dinrail

#endif // DINRAIL_I2DPROFILOMETER2DCONTROL_H
