// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_2DPROFILOMETER2D_NWS_YARP_H
#define DINRAIL_2DPROFILOMETER2D_NWS_YARP_H

#include <dinrail/IProfilometer2D.h>
#include <dinrail/IProfilometer2DControl.h>
#include <dinrail/Profilometer2DYARPData.h>
#include <dinrail/Profilometer2DYARPRPC.h>

#include <yarp/dev/DeviceDriver.h>
#include <yarp/dev/WrapperSingle.h>
#include <yarp/os/BufferedPort.h>
#include <yarp/os/PeriodicThread.h>
#include <yarp/os/Port.h>

#include <mutex>
#include <string>

// clang-format off
/**
 * @brief `dr_profilometer2d_nws_yarp`: network wrapper server for dinrail::IProfilometer2D.
 *
 * | Parameter name | Type   | Units | Default Value | Required | Description                                     |
 * |:--------------:|:------:|:-----:|:-------------:|:--------:|:-----------------------------------------------:|
 * | name           | string | -     | -             | Yes      | Prefix of the opened ports, must start with '/' |
 * | period         | double | s     | 0.02          | No       | Period of the streaming thread                  |
 *
 * Opened ports:
 * - `<name>/data:o`: streams the last profile as a dinrail::Profilometer2DYARPData;
 * - `<name>/rpc:i`: serves the dinrail::Profilometer2DYARPRPC service.
 *
 * Profiles include aligned X/Z/intensity vectors. Acquisition RPCs are forwarded
 * if the attached device also implements dinrail::IProfilometer2DControl;
 * otherwise they return Unimplemented. Publication has no separate on/off control.
 */
// clang-format on
class DinRailProfilometer2DNWSYarp : public yarp::dev::DeviceDriver,
                                      public yarp::os::PeriodicThread,
                                      public yarp::dev::WrapperSingle,
                                      public dinrail::Profilometer2DYARPRPC
{
public:
    DinRailProfilometer2DNWSYarp();
    DinRailProfilometer2DNWSYarp(const DinRailProfilometer2DNWSYarp&) = delete;
    DinRailProfilometer2DNWSYarp(DinRailProfilometer2DNWSYarp&&) = delete;
    DinRailProfilometer2DNWSYarp& operator=(const DinRailProfilometer2DNWSYarp&) = delete;
    DinRailProfilometer2DNWSYarp& operator=(DinRailProfilometer2DNWSYarp&&) = delete;
    ~DinRailProfilometer2DNWSYarp() override;

    // yarp::dev::DeviceDriver
    bool open(yarp::os::Searchable& config) override;
    bool close() override;

    // yarp::dev::WrapperSingle
    bool attach(yarp::dev::PolyDriver* poly) override;
    bool detach() override;

    // yarp::os::PeriodicThread
    void run() override;

    // dinrail::Profilometer2DYARPRPC
    dinrail::Profilometer2DYARPFrameName getProfilometer2DFrameNameRPC() override;
    dinrail::Profilometer2DYARPSize getProfileSizeRPC() override;
    dinrail::Profilometer2DYARPMeasurementRange getProfileMeasurementRangeRPC() override;
    dinrail::Profilometer2DYARPStatus startAcquisitionRPC() override;
    dinrail::Profilometer2DYARPStatus stopAcquisitionRPC() override;
    dinrail::Profilometer2DYARPAcquisitionState getAcquisitionStateRPC() override;

private:
    std::mutex m_mutex;
    dinrail::IProfilometer2D* m_sensor{nullptr};
    dinrail::IProfilometer2DControl* m_control{nullptr};

    std::string m_name;
    double m_period{0.02};

    yarp::os::BufferedPort<dinrail::Profilometer2DYARPData> m_dataPort;
    yarp::os::Port m_rpcPort;
};

#endif // DINRAIL_2DPROFILOMETER2D_NWS_YARP_H
