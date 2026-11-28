// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_YARP2DPROFILESENSORADAPTERS_H
#define DINRAIL_YARP2DPROFILESENSORADAPTERS_H

#include <dinrail/I2DProfileSensor.h>
#include <dinrail/I2DProfileSensorControl.h>
#include <dinrail/InterfaceAdapter.h>

namespace dinrail
{

/**
 * @brief Identity adapter exposing a native dinrail::I2DProfileSensor through YARP.
 *
 * YARP does not provide an equivalent interface, so dinrail::I2DProfileSensor is
 * exposed as-is by YarpDeviceFromDinrail wrappers.
 */
template <>
class InterfaceAdapter<dinrail::I2DProfileSensor, dinrail::I2DProfileSensor>
    : public InterfaceAdapterBase<dinrail::I2DProfileSensor, dinrail::I2DProfileSensor>
{
public:
    using InterfaceAdapterBase::InterfaceAdapterBase;
    Status getProfileSensorStatus(ProfileSensorStatus& status) override;
    Status getProfileSensorFrameName(std::string& frameName) override;
    Status getProfileSize(std::size_t& size) override;
    Status getProfileMeasurementRange(ProfileSensorMeasurementRange& range) override;
    Status getProfile(VectorProxy<double>::Ref x,
                      VectorProxy<double>::Ref z,
                      VectorProxy<double>::Ref intensity,
                      Stamp& stamp) override;
};

/**
 * @brief Identity adapter exposing native acquisition control through YARP.
 */
template <>
class InterfaceAdapter<dinrail::I2DProfileSensorControl, dinrail::I2DProfileSensorControl>
    : public InterfaceAdapterBase<dinrail::I2DProfileSensorControl,
                                  dinrail::I2DProfileSensorControl>
{
public:
    using InterfaceAdapterBase::InterfaceAdapterBase;
    Status startAcquisition() override;
    Status stopAcquisition() override;
    Status getAcquisitionState(ProfileSensorAcquisitionState& state) override;
};

} // namespace dinrail

#endif // DINRAIL_YARP2DPROFILESENSORADAPTERS_H
