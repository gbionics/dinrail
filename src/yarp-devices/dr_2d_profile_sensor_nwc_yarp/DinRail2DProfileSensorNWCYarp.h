// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_2DPROFILESENSOR_NWC_YARP_H
#define DINRAIL_2DPROFILESENSOR_NWC_YARP_H

#include <dinrail/I2DProfileSensor.h>
#include <dinrail/I2DProfileSensorControl.h>
#include <dinrail/ProfileSensor2DYARPData.h>
#include <dinrail/ProfileSensor2DYARPRPC.h>

#include <yarp/dev/DeviceDriver.h>
#include <yarp/os/BufferedPort.h>
#include <yarp/os/Port.h>
#include <yarp/os/TypedReaderCallback.h>

#include <mutex>
#include <string>

// clang-format off
/**
 * @brief `dr_2d_profile_sensor_nwc_yarp`: network wrapper client for dinrail::I2DProfileSensor.
 *
 * Connects to the ports opened by `dr_2d_profile_sensor_nws_yarp`.
 * Also exposes dinrail::I2DProfileSensorControl over RPC. Control calls return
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
class DinRail2DProfileSensorNWCYarp
    : public yarp::dev::DeviceDriver,
      public dinrail::I2DProfileSensor,
      public dinrail::I2DProfileSensorControl,
      public yarp::os::TypedReaderCallback<dinrail::ProfileSensor2DYARPData>
{
public:
    DinRail2DProfileSensorNWCYarp() = default;
    DinRail2DProfileSensorNWCYarp(const DinRail2DProfileSensorNWCYarp&) = delete;
    DinRail2DProfileSensorNWCYarp(DinRail2DProfileSensorNWCYarp&&) = delete;
    DinRail2DProfileSensorNWCYarp& operator=(const DinRail2DProfileSensorNWCYarp&) = delete;
    DinRail2DProfileSensorNWCYarp& operator=(DinRail2DProfileSensorNWCYarp&&) = delete;
    ~DinRail2DProfileSensorNWCYarp() override;

    // yarp::dev::DeviceDriver
    bool open(yarp::os::Searchable& config) override;
    bool close() override;

    // yarp::os::TypedReaderCallback
    using yarp::os::TypedReaderCallback<dinrail::ProfileSensor2DYARPData>::onRead;
    void onRead(dinrail::ProfileSensor2DYARPData& data) override;

    // dinrail::I2DProfileSensor
    dinrail::Status getProfileSensorStatus(dinrail::ProfileSensorStatus& status) override;
    dinrail::Status getProfileSensorFrameName(std::string& frameName) override;
    dinrail::Status getProfileSize(std::size_t& size) override;
    dinrail::Status
    getProfileMeasurementRange(dinrail::ProfileSensorMeasurementRange& range) override;
    dinrail::Status getProfile(dinrail::VectorProxy<double>::Ref x,
                               dinrail::VectorProxy<double>::Ref z,
                               dinrail::VectorProxy<double>::Ref intensity,
                               dinrail::Stamp& stamp) override;

    // dinrail::I2DProfileSensorControl
    dinrail::Status startAcquisition() override;
    dinrail::Status stopAcquisition() override;
    dinrail::Status getAcquisitionState(dinrail::ProfileSensorAcquisitionState& state) override;

private:
    // Must be called with m_dataMutex locked.
    bool isLastDataTooOld() const;

    double m_timeout{0.1};

    yarp::os::BufferedPort<dinrail::ProfileSensor2DYARPData> m_dataPort;
    yarp::os::Port m_rpcPort;

    std::mutex m_rpcMutex;
    dinrail::ProfileSensor2DYARPRPC m_rpc;

    mutable std::mutex m_dataMutex;
    bool m_dataReceived{false};
    double m_lastReceivedTime{0.0};
    dinrail::ProfileSensor2DYARPData m_lastData;
};

#endif // DINRAIL_2DPROFILESENSOR_NWC_YARP_H
