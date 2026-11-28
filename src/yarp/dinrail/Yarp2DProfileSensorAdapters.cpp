// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include <dinrail/Yarp2DProfileSensorAdapters.h>

namespace dinrail
{

using ProfileSensorIdentityAdapter
    = InterfaceAdapter<dinrail::I2DProfileSensor, dinrail::I2DProfileSensor>;

Status ProfileSensorIdentityAdapter::getProfileSensorStatus(ProfileSensorStatus& status)
{
    return source().getProfileSensorStatus(status);
}

Status ProfileSensorIdentityAdapter::getProfileSensorFrameName(std::string& frameName)
{
    return source().getProfileSensorFrameName(frameName);
}

Status ProfileSensorIdentityAdapter::getProfileSize(std::size_t& size)
{
    return source().getProfileSize(size);
}

Status
ProfileSensorIdentityAdapter::getProfileMeasurementRange(ProfileSensorMeasurementRange& range)
{
    return source().getProfileMeasurementRange(range);
}

Status ProfileSensorIdentityAdapter::getProfile(VectorProxy<double>::Ref x,
                                                VectorProxy<double>::Ref z,
                                                VectorProxy<double>::Ref intensity,
                                                Stamp& stamp)
{
    return source().getProfile(x, z, intensity, stamp);
}

using ProfileSensorControlIdentityAdapter
    = InterfaceAdapter<dinrail::I2DProfileSensorControl, dinrail::I2DProfileSensorControl>;

Status ProfileSensorControlIdentityAdapter::startAcquisition()
{
    return source().startAcquisition();
}

Status ProfileSensorControlIdentityAdapter::stopAcquisition()
{
    return source().stopAcquisition();
}

Status ProfileSensorControlIdentityAdapter::getAcquisitionState(ProfileSensorAcquisitionState& state)
{
    return source().getAcquisitionState(state);
}

} // namespace dinrail
