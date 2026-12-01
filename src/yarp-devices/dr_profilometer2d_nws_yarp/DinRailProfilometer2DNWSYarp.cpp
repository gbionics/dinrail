// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "DinRailProfilometer2DNWSYarp.h"

#include <dinrail/YarpStampConverter.h>

#include <yarp/dev/PolyDriver.h>
#include <yarp/os/LogComponent.h>
#include <yarp/os/LogStream.h>
#include <yarp/os/Stamp.h>

namespace
{
YARP_LOG_COMPONENT(PROFILOMETER2D_NWS, "dinrail.devices.dr_profilometer2d_nws_yarp")

std::int32_t toWire(dinrail::StatusCode code)
{
    return static_cast<std::int32_t>(code);
}

} // namespace

DinRailProfilometer2DNWSYarp::DinRailProfilometer2DNWSYarp()
    : yarp::os::PeriodicThread(0.02)
{
}

DinRailProfilometer2DNWSYarp::~DinRailProfilometer2DNWSYarp()
{
    close();
}

bool DinRailProfilometer2DNWSYarp::open(yarp::os::Searchable& config)
{
    if (!config.check("name") || !config.find("name").isString())
    {
        yCError(PROFILOMETER2D_NWS) << "Missing required string parameter 'name'";
        return false;
    }
    m_name = config.find("name").asString();
    if (m_name.empty() || m_name[0] != '/')
    {
        yCError(PROFILOMETER2D_NWS) << "Parameter 'name' must start with '/', got" << m_name;
        return false;
    }

    m_period = config.check("period", yarp::os::Value(0.02)).asFloat64();
    if (m_period <= 0.0)
    {
        yCError(PROFILOMETER2D_NWS) << "Parameter 'period' must be positive, got" << m_period;
        return false;
    }

    const std::string dataPortName = m_name + "/data:o";
    const std::string rpcPortName = m_name + "/rpc:i";

    if (!m_dataPort.open(dataPortName))
    {
        yCError(PROFILOMETER2D_NWS) << "Failed to open port" << dataPortName;
        return false;
    }
    if (!m_rpcPort.open(rpcPortName))
    {
        yCError(PROFILOMETER2D_NWS) << "Failed to open port" << rpcPortName;
        m_dataPort.close();
        return false;
    }
    if (!this->yarp().attachAsServer(m_rpcPort))
    {
        yCError(PROFILOMETER2D_NWS) << "Failed to attach RPC server to port" << rpcPortName;
        m_rpcPort.close();
        m_dataPort.close();
        return false;
    }

    return true;
}

bool DinRailProfilometer2DNWSYarp::close()
{
    detach();
    m_rpcPort.interrupt();
    m_rpcPort.close();
    m_dataPort.interrupt();
    m_dataPort.close();
    return true;
}

bool DinRailProfilometer2DNWSYarp::attach(yarp::dev::PolyDriver* poly)
{
    if (poly == nullptr || !poly->isValid())
    {
        yCError(PROFILOMETER2D_NWS) << "Invalid device passed to attach";
        return false;
    }

    dinrail::IProfilometer2D* sensor = nullptr;
    if (!poly->view(sensor) || sensor == nullptr)
    {
        yCError(PROFILOMETER2D_NWS) << "Attached device does not implement "
                                      "dinrail::IProfilometer2D";
        return false;
    }

    dinrail::IProfilometer2DControl* control = nullptr;
    poly->view(control);

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_sensor = sensor;
        m_control = control;
    }

    setPeriod(m_period);
    return start();
}

bool DinRailProfilometer2DNWSYarp::detach()
{
    if (isRunning())
    {
        stop();
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    m_sensor = nullptr;
    m_control = nullptr;
    return true;
}

void DinRailProfilometer2DNWSYarp::run()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_sensor == nullptr)
    {
        return;
    }

    dinrail::Profilometer2DYARPData& data = m_dataPort.prepare();

    dinrail::Profilometer2DStatus sensorStatus = dinrail::Profilometer2DStatus::Unknown;
    if (!m_sensor->getProfilometer2DStatus(sensorStatus).ok())
    {
        sensorStatus = dinrail::Profilometer2DStatus::Unknown;
    }
    data.sensor_status = static_cast<std::int32_t>(sensorStatus);

    dinrail::Stamp stamp;
    dinrail::Status profileStatus = m_sensor->getProfile(data.x, data.z, data.intensity, stamp);
    if (profileStatus.ok()
        && (data.x.size() != data.z.size() || data.x.size() != data.intensity.size()))
    {
        yCError(PROFILOMETER2D_NWS) << "Profile X/Z/intensity vectors have different sizes";
        profileStatus = dinrail::Status(dinrail::StatusCode::DataLoss);
    }
    data.profile_status_code = toWire(profileStatus.code());
    if (!profileStatus.ok())
    {
        data.x.clear();
        data.z.clear();
        data.intensity.clear();
    }
    data.timestamp_ns = stamp.time.count();
    data.sequence_number = stamp.sequenceNumber;

    yarp::os::Stamp envelope = dinrail::toYarpStamp(stamp);
    m_dataPort.setEnvelope(envelope);
    m_dataPort.write();
}

dinrail::Profilometer2DYARPFrameName DinRailProfilometer2DNWSYarp::getProfilometer2DFrameNameRPC()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    dinrail::Profilometer2DYARPFrameName reply;
    if (m_sensor == nullptr)
    {
        reply.status_code = toWire(dinrail::StatusCode::FailedPrecondition);
        return reply;
    }

    reply.status_code = toWire(m_sensor->getProfilometer2DFrameName(reply.frame_name).code());
    return reply;
}

dinrail::Profilometer2DYARPStatus DinRailProfilometer2DNWSYarp::startAcquisitionRPC()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    dinrail::Profilometer2DYARPStatus reply;
    if (m_sensor == nullptr)
    {
        reply.status_code = toWire(dinrail::StatusCode::FailedPrecondition);
    } else if (m_control == nullptr)
    {
        reply.status_code = toWire(dinrail::StatusCode::Unimplemented);
    } else
    {
        reply.status_code = toWire(m_control->startAcquisition().code());
    }
    return reply;
}

dinrail::Profilometer2DYARPStatus DinRailProfilometer2DNWSYarp::stopAcquisitionRPC()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    dinrail::Profilometer2DYARPStatus reply;
    if (m_sensor == nullptr)
    {
        reply.status_code = toWire(dinrail::StatusCode::FailedPrecondition);
    } else if (m_control == nullptr)
    {
        reply.status_code = toWire(dinrail::StatusCode::Unimplemented);
    } else
    {
        reply.status_code = toWire(m_control->stopAcquisition().code());
    }
    return reply;
}

dinrail::Profilometer2DYARPAcquisitionState
DinRailProfilometer2DNWSYarp::getAcquisitionStateRPC()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    dinrail::Profilometer2DYARPAcquisitionState reply;
    if (m_sensor == nullptr)
    {
        reply.status_code = toWire(dinrail::StatusCode::FailedPrecondition);
    } else if (m_control == nullptr)
    {
        reply.status_code = toWire(dinrail::StatusCode::Unimplemented);
    } else
    {
        auto state = dinrail::Profilometer2DAcquisitionState::Stopped;
        const auto status = m_control->getAcquisitionState(state);
        reply.status_code = toWire(status.code());
        if (status.ok())
        {
            reply.acquiring = state == dinrail::Profilometer2DAcquisitionState::Acquiring;
        }
    }
    return reply;
}

dinrail::Profilometer2DYARPSize DinRailProfilometer2DNWSYarp::getProfileSizeRPC()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    dinrail::Profilometer2DYARPSize reply;
    if (m_sensor == nullptr)
    {
        reply.status_code = toWire(dinrail::StatusCode::FailedPrecondition);
        return reply;
    }
    std::size_t size = 0;
    reply.status_code = toWire(m_sensor->getProfileSize(size).code());
    reply.size = static_cast<std::int64_t>(size);
    return reply;
}

dinrail::Profilometer2DYARPMeasurementRange
DinRailProfilometer2DNWSYarp::getProfileMeasurementRangeRPC()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    dinrail::Profilometer2DYARPMeasurementRange reply;
    if (m_sensor == nullptr)
    {
        reply.status_code = toWire(dinrail::StatusCode::FailedPrecondition);
        return reply;
    }
    dinrail::Profilometer2DMeasurementRange range;
    reply.status_code = toWire(m_sensor->getProfileMeasurementRange(range).code());
    reply.z_min = range.zMin;
    reply.z_max = range.zMax;
    reply.x_min_at_z_min = range.xMinAtZMin;
    reply.x_max_at_z_min = range.xMaxAtZMin;
    reply.x_min_at_z_max = range.xMinAtZMax;
    reply.x_max_at_z_max = range.xMaxAtZMax;
    return reply;
}
