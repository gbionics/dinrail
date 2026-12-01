// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_YARP2DPROFILOMETER2DADAPTERS_H
#define DINRAIL_YARP2DPROFILOMETER2DADAPTERS_H

#include <dinrail/IProfilometer2D.h>
#include <dinrail/IProfilometer2DControl.h>
#include <dinrail/InterfaceAdapter.h>

namespace dinrail
{

/**
 * @brief Identity adapter exposing a native dinrail::IProfilometer2D through YARP.
 *
 * YARP does not provide an equivalent interface, so dinrail::IProfilometer2D is
 * exposed as-is by YarpDeviceFromDinrail wrappers.
 */
template <>
class InterfaceAdapter<dinrail::IProfilometer2D, dinrail::IProfilometer2D>
    : public InterfaceAdapterBase<dinrail::IProfilometer2D, dinrail::IProfilometer2D>
{
public:
    using InterfaceAdapterBase::InterfaceAdapterBase;
    Status getProfilometer2DStatus(Profilometer2DStatus& status) override;
    Status getProfilometer2DFrameName(std::string& frameName) override;
    Status getProfileSize(std::size_t& size) override;
    Status getProfileMeasurementRange(Profilometer2DMeasurementRange& range) override;
    Status getProfile(VectorProxy<double>::Ref x,
                      VectorProxy<double>::Ref z,
                      VectorProxy<double>::Ref intensity,
                      Stamp& stamp) override;
};

/**
 * @brief Identity adapter exposing native acquisition control through YARP.
 */
template <>
class InterfaceAdapter<dinrail::IProfilometer2DControl, dinrail::IProfilometer2DControl>
    : public InterfaceAdapterBase<dinrail::IProfilometer2DControl,
                                  dinrail::IProfilometer2DControl>
{
public:
    using InterfaceAdapterBase::InterfaceAdapterBase;
    Status startAcquisition() override;
    Status stopAcquisition() override;
    Status getAcquisitionState(Profilometer2DAcquisitionState& state) override;
};

} // namespace dinrail

#endif // DINRAIL_YARP2DPROFILOMETER2DADAPTERS_H
