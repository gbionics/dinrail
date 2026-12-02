// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include <dinrail/YarpProfilometer2DAdapters.h>

namespace dinrail
{

using Profilometer2DIdentityAdapter
    = InterfaceAdapter<dinrail::IProfilometer2D, dinrail::IProfilometer2D>;

Status Profilometer2DIdentityAdapter::getProfilometer2DStatus(Profilometer2DStatus& status)
{
    return source().getProfilometer2DStatus(status);
}

Status Profilometer2DIdentityAdapter::getProfilometer2DFrameName(std::string& frameName)
{
    return source().getProfilometer2DFrameName(frameName);
}

Status Profilometer2DIdentityAdapter::getProfileSize(std::size_t& size)
{
    return source().getProfileSize(size);
}

Status
Profilometer2DIdentityAdapter::getProfileMeasurementRange(Profilometer2DMeasurementRange& range)
{
    return source().getProfileMeasurementRange(range);
}

Status Profilometer2DIdentityAdapter::getProfile(VectorProxy<double>::Ref x,
                                                 VectorProxy<double>::Ref z,
                                                 VectorProxy<double>::Ref intensity,
                                                 Stamp& stamp)
{
    return source().getProfile(x, z, intensity, stamp);
}

using Profilometer2DControlIdentityAdapter
    = InterfaceAdapter<dinrail::IProfilometer2DControl, dinrail::IProfilometer2DControl>;

Status Profilometer2DControlIdentityAdapter::startAcquisition()
{
    return source().startAcquisition();
}

Status Profilometer2DControlIdentityAdapter::stopAcquisition()
{
    return source().stopAcquisition();
}

Status
Profilometer2DControlIdentityAdapter::getAcquisitionState(Profilometer2DAcquisitionState& state)
{
    return source().getAcquisitionState(state);
}

} // namespace dinrail
