// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "DinRail2DProfileSensorNWSYarp.h"

#include <dinrail/YarpStampConverter.h>

#include <yarp/dev/PolyDriver.h>
#include <yarp/os/LogComponent.h>
#include <yarp/os/LogStream.h>
#include <yarp/os/Stamp.h>

namespace
{
YARP_LOG_COMPONENT(PROFILESENSOR_NWS, "dinrail.devices.dr_2d_profile_sensor_nws_yarp")

std::int32_t toWire(dinrail::StatusCode code)
{
    return static_cast<std::int32_t>(code);
}

} // namespace

DinRail2DProfileSensorNWSYarp::DinRail2DProfileSensorNWSYarp()
    : yarp::os::PeriodicThread(0.02)
{
}

DinRail2DProfileSensorNWSYarp::~DinRail2DProfileSensorNWSYarp()
{
    close();
}

bool DinRail2DProfileSensorNWSYarp::open(yarp::os::Searchable& config)
{
    if (!config.check("name") || !config.find("name").isString())
    {
        yCError(PROFILESENSOR_NWS) << "Missing required string parameter 'name'";
        return false;
    }
    m_name = config.find("name").asString();
    if (m_name.empty() || m_name[0] != '/')
    {
        yCError(PROFILESENSOR_NWS) << "Parameter 'name' must start with '/', got" << m_name;
        return false;
    }

    m_period = config.check("period", yarp::os::Value(0.02)).asFloat64();
    if (m_period <= 0.0)
    {
        yCError(PROFILESENSOR_NWS) << "Parameter 'period' must be positive, got" << m_period;
        return false;
    }

    const std::string dataPortName = m_name + "/data:o";
    const std::string rpcPortName = m_name + "/rpc:i";

    if (!m_dataPort.open(dataPortName))
    {
        yCError(PROFILESENSOR_NWS) << "Failed to open port" << dataPortName;
        return false;
    }
    if (!m_rpcPort.open(rpcPortName))
    {
        yCError(PROFILESENSOR_NWS) << "Failed to open port" << rpcPortName;
        m_dataPort.close();
        return false;
    }
    if (!this->yarp().attachAsServer(m_rpcPort))
    {
        yCError(PROFILESENSOR_NWS) << "Failed to attach RPC server to port" << rpcPortName;
        m_rpcPort.close();
        m_dataPort.close();
        return false;
    }

    return true;
}

bool DinRail2DProfileSensorNWSYarp::close()
{
    detach();
    m_rpcPort.interrupt();
    m_rpcPort.close();
    m_dataPort.interrupt();
    m_dataPort.close();
    return true;
}

bool DinRail2DProfileSensorNWSYarp::attach(yarp::dev::PolyDriver* poly)
{
    if (poly == nullptr || !poly->isValid())
    {
        yCError(PROFILESENSOR_NWS) << "Invalid device passed to attach";
        return false;
    }

    dinrail::I2DProfileSensor* sensor = nullptr;
    if (!poly->view(sensor) || sensor == nullptr)
    {
        yCError(PROFILESENSOR_NWS) << "Attached device does not implement "
                                      "dinrail::I2DProfileSensor";
        return false;
    }

    dinrail::I2DProfileSensorControl* control = nullptr;
    poly->view(control);

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_sensor = sensor;
        m_control = control;
    }

    setPeriod(m_period);
    return start();
}

bool DinRail2DProfileSensorNWSYarp::detach()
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

void DinRail2DProfileSensorNWSYarp::run()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_sensor == nullptr)
    {
        return;
    }

    dinrail::ProfileSensor2DYARPData& data = m_dataPort.prepare();

    dinrail::ProfileSensorStatus sensorStatus = dinrail::ProfileSensorStatus::Unknown;
    if (!m_sensor->getProfileSensorStatus(sensorStatus).ok())
    {
        sensorStatus = dinrail::ProfileSensorStatus::Unknown;
    }
    data.sensor_status = static_cast<std::int32_t>(sensorStatus);

    dinrail::Stamp stamp;
    dinrail::Status profileStatus = m_sensor->getProfile(data.x, data.z, data.intensity, stamp);
    if (profileStatus.ok()
        && (data.x.size() != data.z.size() || data.x.size() != data.intensity.size()))
    {
        yCError(PROFILESENSOR_NWS) << "Profile X/Z/intensity vectors have different sizes";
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

dinrail::ProfileSensor2DYARPFrameName DinRail2DProfileSensorNWSYarp::getProfileSensorFrameNameRPC()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    dinrail::ProfileSensor2DYARPFrameName reply;
    if (m_sensor == nullptr)
    {
        reply.status_code = toWire(dinrail::StatusCode::FailedPrecondition);
        return reply;
    }

    reply.status_code = toWire(m_sensor->getProfileSensorFrameName(reply.frame_name).code());
    return reply;
}

dinrail::ProfileSensor2DYARPStatus DinRail2DProfileSensorNWSYarp::startAcquisitionRPC()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    dinrail::ProfileSensor2DYARPStatus reply;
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

dinrail::ProfileSensor2DYARPStatus DinRail2DProfileSensorNWSYarp::stopAcquisitionRPC()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    dinrail::ProfileSensor2DYARPStatus reply;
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

dinrail::ProfileSensor2DYARPAcquisitionState
DinRail2DProfileSensorNWSYarp::getAcquisitionStateRPC()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    dinrail::ProfileSensor2DYARPAcquisitionState reply;
    if (m_sensor == nullptr)
    {
        reply.status_code = toWire(dinrail::StatusCode::FailedPrecondition);
    } else if (m_control == nullptr)
    {
        reply.status_code = toWire(dinrail::StatusCode::Unimplemented);
    } else
    {
        auto state = dinrail::ProfileSensorAcquisitionState::Stopped;
        const auto status = m_control->getAcquisitionState(state);
        reply.status_code = toWire(status.code());
        if (status.ok())
        {
            reply.acquiring = state == dinrail::ProfileSensorAcquisitionState::Acquiring;
        }
    }
    return reply;
}

dinrail::ProfileSensor2DYARPSize DinRail2DProfileSensorNWSYarp::getProfileSizeRPC()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    dinrail::ProfileSensor2DYARPSize reply;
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

dinrail::ProfileSensor2DYARPMeasurementRange
DinRail2DProfileSensorNWSYarp::getProfileMeasurementRangeRPC()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    dinrail::ProfileSensor2DYARPMeasurementRange reply;
    if (m_sensor == nullptr)
    {
        reply.status_code = toWire(dinrail::StatusCode::FailedPrecondition);
        return reply;
    }
    dinrail::ProfileSensorMeasurementRange range;
    reply.status_code = toWire(m_sensor->getProfileMeasurementRange(range).code());
    reply.x_min = range.xMin;
    reply.x_max = range.xMax;
    reply.z_min = range.zMin;
    reply.z_max = range.zMax;
    return reply;
}
