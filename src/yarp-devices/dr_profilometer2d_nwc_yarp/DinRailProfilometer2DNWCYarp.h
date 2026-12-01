// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_2DPROFILOMETER2D_NWC_YARP_H
#define DINRAIL_2DPROFILOMETER2D_NWC_YARP_H

#include <dinrail/IProfilometer2D.h>
#include <dinrail/IProfilometer2DControl.h>
#include <dinrail/Profilometer2DYARPData.h>
#include <dinrail/Profilometer2DYARPRPC.h>

#include <yarp/dev/DeviceDriver.h>
#include <yarp/os/BufferedPort.h>
#include <yarp/os/Port.h>
#include <yarp/os/TypedReaderCallback.h>

#include <mutex>
#include <string>

// clang-format off
/**
 * @brief `dr_profilometer2d_nwc_yarp`: network wrapper client for dinrail::IProfilometer2D.
 *
 * Connects to the ports opened by `dr_profilometer2d_nws_yarp`.
 * Also exposes dinrail::IProfilometer2DControl over RPC. Control calls return
 * Unimplemented if the server's attached device does not support acquisition control.
 *
 * | Parameter name | Type   | Units | Default Value | Required | Description                                                       |
 * |:--------------:|:------:|:-----:|:-------------:|:--------:|:-----------------------------------------------------------------:|
 * | remote         | string | -     | -             | Yes      | Prefix of the ports opened by the server (its `name` parameter)   |
 * | local          | string | -     | -             | Yes      | Prefix of the ports opened by this client                         |
 * | carrier        | string | -     | tcp           | No       | Carrier used for the streaming connection                         |
 * | timeout        | double | s     | 0.1           | No       | Age after which the last received profile is considered too old  |
 */
// clang-format on
class DinRailProfilometer2DNWCYarp
    : public yarp::dev::DeviceDriver,
      public dinrail::IProfilometer2D,
      public dinrail::IProfilometer2DControl,
      public yarp::os::TypedReaderCallback<dinrail::Profilometer2DYARPData>
{
public:
    DinRailProfilometer2DNWCYarp() = default;
    DinRailProfilometer2DNWCYarp(const DinRailProfilometer2DNWCYarp&) = delete;
    DinRailProfilometer2DNWCYarp(DinRailProfilometer2DNWCYarp&&) = delete;
    DinRailProfilometer2DNWCYarp& operator=(const DinRailProfilometer2DNWCYarp&) = delete;
    DinRailProfilometer2DNWCYarp& operator=(DinRailProfilometer2DNWCYarp&&) = delete;
    ~DinRailProfilometer2DNWCYarp() override;

    // yarp::dev::DeviceDriver
    bool open(yarp::os::Searchable& config) override;
    bool close() override;

    // yarp::os::TypedReaderCallback
    using yarp::os::TypedReaderCallback<dinrail::Profilometer2DYARPData>::onRead;
    void onRead(dinrail::Profilometer2DYARPData& data) override;

    // dinrail::IProfilometer2D
    dinrail::Status getProfilometer2DStatus(dinrail::Profilometer2DStatus& status) override;
    dinrail::Status getProfilometer2DFrameName(std::string& frameName) override;
    dinrail::Status getProfileSize(std::size_t& size) override;
    dinrail::Status
    getProfileMeasurementRange(dinrail::Profilometer2DMeasurementRange& range) override;
    dinrail::Status getProfile(dinrail::VectorProxy<double>::Ref x,
                               dinrail::VectorProxy<double>::Ref z,
                               dinrail::VectorProxy<double>::Ref intensity,
                               dinrail::Stamp& stamp) override;

    // dinrail::IProfilometer2DControl
    dinrail::Status startAcquisition() override;
    dinrail::Status stopAcquisition() override;
    dinrail::Status getAcquisitionState(dinrail::Profilometer2DAcquisitionState& state) override;

private:
    // Must be called with m_dataMutex locked.
    bool isLastDataTooOld() const;

    double m_timeout{0.1};

    yarp::os::BufferedPort<dinrail::Profilometer2DYARPData> m_dataPort;
    yarp::os::Port m_rpcPort;

    std::mutex m_rpcMutex;
    dinrail::Profilometer2DYARPRPC m_rpc;

    mutable std::mutex m_dataMutex;
    bool m_dataReceived{false};
    double m_lastReceivedTime{0.0};
    dinrail::Profilometer2DYARPData m_lastData;
};

#endif // DINRAIL_2DPROFILOMETER2D_NWC_YARP_H
