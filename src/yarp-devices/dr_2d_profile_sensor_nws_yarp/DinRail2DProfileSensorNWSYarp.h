// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_2DPROFILESENSOR_NWS_YARP_H
#define DINRAIL_2DPROFILESENSOR_NWS_YARP_H

#include <dinrail/I2DProfileSensor.h>
#include <dinrail/I2DProfileSensorControl.h>
#include <dinrail/ProfileSensor2DYARPData.h>
#include <dinrail/ProfileSensor2DYARPRPC.h>

#include <yarp/dev/DeviceDriver.h>
#include <yarp/dev/WrapperSingle.h>
#include <yarp/os/BufferedPort.h>
#include <yarp/os/PeriodicThread.h>
#include <yarp/os/Port.h>

#include <mutex>
#include <string>

// clang-format off
/**
 * @brief `dr_2d_profile_sensor_nws_yarp`: network wrapper server for dinrail::I2DProfileSensor.
 *
 * | Parameter name | Type   | Units | Default Value | Required | Description                                     |
 * |:--------------:|:------:|:-----:|:-------------:|:--------:|:-----------------------------------------------:|
 * | name           | string | -     | -             | Yes      | Prefix of the opened ports, must start with '/' |
 * | period         | double | s     | 0.02          | No       | Period of the streaming thread                  |
 *
 * Opened ports:
 * - `<name>/data:o`: streams the last profile as a dinrail::ProfileSensor2DYARPData;
 * - `<name>/rpc:i`: serves the dinrail::ProfileSensor2DYARPRPC service.
 *
 * Profiles include aligned X/Z/intensity vectors. Acquisition RPCs are forwarded
 * if the attached device also implements dinrail::I2DProfileSensorControl;
 * otherwise they return Unimplemented. Publication has no separate on/off control.
 */
// clang-format on
class DinRail2DProfileSensorNWSYarp : public yarp::dev::DeviceDriver,
                                      public yarp::os::PeriodicThread,
                                      public yarp::dev::WrapperSingle,
                                      public dinrail::ProfileSensor2DYARPRPC
{
public:
    DinRail2DProfileSensorNWSYarp();
    DinRail2DProfileSensorNWSYarp(const DinRail2DProfileSensorNWSYarp&) = delete;
    DinRail2DProfileSensorNWSYarp(DinRail2DProfileSensorNWSYarp&&) = delete;
    DinRail2DProfileSensorNWSYarp& operator=(const DinRail2DProfileSensorNWSYarp&) = delete;
    DinRail2DProfileSensorNWSYarp& operator=(DinRail2DProfileSensorNWSYarp&&) = delete;
    ~DinRail2DProfileSensorNWSYarp() override;

    // yarp::dev::DeviceDriver
    bool open(yarp::os::Searchable& config) override;
    bool close() override;

    // yarp::dev::WrapperSingle
    bool attach(yarp::dev::PolyDriver* poly) override;
    bool detach() override;

    // yarp::os::PeriodicThread
    void run() override;

    // dinrail::ProfileSensor2DYARPRPC
    dinrail::ProfileSensor2DYARPFrameName getProfileSensorFrameNameRPC() override;
    dinrail::ProfileSensor2DYARPSize getProfileSizeRPC() override;
    dinrail::ProfileSensor2DYARPMeasurementRange getProfileMeasurementRangeRPC() override;
    dinrail::ProfileSensor2DYARPStatus startAcquisitionRPC() override;
    dinrail::ProfileSensor2DYARPStatus stopAcquisitionRPC() override;
    dinrail::ProfileSensor2DYARPAcquisitionState getAcquisitionStateRPC() override;

private:
    std::mutex m_mutex;
    dinrail::I2DProfileSensor* m_sensor{nullptr};
    dinrail::I2DProfileSensorControl* m_control{nullptr};

    std::string m_name;
    double m_period{0.02};

    yarp::os::BufferedPort<dinrail::ProfileSensor2DYARPData> m_dataPort;
    yarp::os::Port m_rpcPort;
};

#endif // DINRAIL_2DPROFILESENSOR_NWS_YARP_H
