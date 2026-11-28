// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "DinRail2DProfileSensorNWCYarp.h"

#include <yarp/os/LogComponent.h>
#include <yarp/os/LogStream.h>
#include <yarp/os/Network.h>
#include <yarp/os/Time.h>

#include <algorithm>
#include <chrono>

namespace
{
YARP_LOG_COMPONENT(PROFILESENSOR_NWC, "dinrail.devices.dr_2d_profile_sensor_nwc_yarp")

dinrail::Status fromWire(std::int32_t code)
{
    return dinrail::Status(static_cast<dinrail::StatusCode>(code));
}

bool getRequiredString(yarp::os::Searchable& config, const std::string& key, std::string& value)
{
    if (!config.check(key) || !config.find(key).isString())
    {
        yCError(PROFILESENSOR_NWC) << "Missing required string parameter" << key;
        return false;
    }
    value = config.find(key).asString();
    if (value.empty() || value[0] != '/')
    {
        yCError(PROFILESENSOR_NWC) << "Parameter" << key << "must start with '/', got" << value;
        return false;
    }
    return true;
}

} // namespace

DinRail2DProfileSensorNWCYarp::~DinRail2DProfileSensorNWCYarp()
{
    close();
}

bool DinRail2DProfileSensorNWCYarp::open(yarp::os::Searchable& config)
{
    std::string remote;
    std::string local;
    if (!getRequiredString(config, "remote", remote) || !getRequiredString(config, "local", local))
    {
        return false;
    }
    const std::string carrier = config.check("carrier", yarp::os::Value("tcp")).asString();
    m_timeout = config.check("timeout", yarp::os::Value(0.1)).asFloat64();

    const std::string localDataPortName = local + "/data:i";
    const std::string localRpcPortName = local + "/rpc:o";
    const std::string remoteDataPortName = remote + "/data:o";
    const std::string remoteRpcPortName = remote + "/rpc:i";

    if (!m_dataPort.open(localDataPortName))
    {
        yCError(PROFILESENSOR_NWC) << "Failed to open port" << localDataPortName;
        return false;
    }
    if (!m_rpcPort.open(localRpcPortName))
    {
        yCError(PROFILESENSOR_NWC) << "Failed to open port" << localRpcPortName;
        close();
        return false;
    }

    if (!yarp::os::Network::connect(remoteDataPortName, localDataPortName, carrier))
    {
        yCError(PROFILESENSOR_NWC) << "Failed to connect" << remoteDataPortName << "to"
                                   << localDataPortName << "with carrier" << carrier;
        close();
        return false;
    }
    if (!yarp::os::Network::connect(localRpcPortName, remoteRpcPortName))
    {
        yCError(PROFILESENSOR_NWC)
            << "Failed to connect" << localRpcPortName << "to" << remoteRpcPortName;
        close();
        return false;
    }

    if (!m_rpc.yarp().attachAsClient(m_rpcPort))
    {
        yCError(PROFILESENSOR_NWC) << "Failed to attach RPC client to port" << localRpcPortName;
        close();
        return false;
    }
    if (!m_rpc.checkProtocolVersion())
    {
        yCError(PROFILESENSOR_NWC) << "Protocol version mismatch with" << remoteRpcPortName;
        close();
        return false;
    }

    m_dataPort.useCallback(*this);
    return true;
}

bool DinRail2DProfileSensorNWCYarp::close()
{
    m_dataPort.disableCallback();
    m_dataPort.interrupt();
    m_dataPort.close();
    m_rpcPort.interrupt();
    m_rpcPort.close();
    return true;
}

void DinRail2DProfileSensorNWCYarp::onRead(dinrail::ProfileSensor2DYARPData& data)
{
    std::lock_guard<std::mutex> lock(m_dataMutex);
    m_lastData = data;
    m_lastReceivedTime = yarp::os::Time::now();
    m_dataReceived = true;
}

bool DinRail2DProfileSensorNWCYarp::isLastDataTooOld() const
{
    return yarp::os::Time::now() - m_lastReceivedTime > m_timeout;
}

dinrail::Status
DinRail2DProfileSensorNWCYarp::getProfileSensorStatus(dinrail::ProfileSensorStatus& status)
{
    std::lock_guard<std::mutex> lock(m_dataMutex);
    if (!m_dataReceived)
    {
        status = dinrail::ProfileSensorStatus::WaitingForFirstRead;
    } else if (isLastDataTooOld())
    {
        status = dinrail::ProfileSensorStatus::Timeout;
    } else
    {
        status = static_cast<dinrail::ProfileSensorStatus>(m_lastData.sensor_status);
    }
    return dinrail::OkStatus();
}

dinrail::Status DinRail2DProfileSensorNWCYarp::getProfileSensorFrameName(std::string& frameName)
{
    std::lock_guard<std::mutex> lock(m_rpcMutex);
    const auto reply = m_rpc.getProfileSensorFrameNameRPC();
    const auto status = fromWire(reply.status_code);
    if (status.ok())
    {
        frameName = reply.frame_name;
    }
    return status;
}

dinrail::Status DinRail2DProfileSensorNWCYarp::getProfileSize(std::size_t& size)
{
    std::lock_guard<std::mutex> lock(m_rpcMutex);
    const auto reply = m_rpc.getProfileSizeRPC();
    const auto status = fromWire(reply.status_code);
    if (status.ok())
    {
        size = static_cast<std::size_t>(reply.size);
    }
    return status;
}

dinrail::Status DinRail2DProfileSensorNWCYarp::getProfileMeasurementRange(
    dinrail::ProfileSensorMeasurementRange& range)
{
    std::lock_guard<std::mutex> lock(m_rpcMutex);
    const auto reply = m_rpc.getProfileMeasurementRangeRPC();
    const auto status = fromWire(reply.status_code);
    if (status.ok())
    {
        range.xMin = reply.x_min;
        range.xMax = reply.x_max;
        range.zMin = reply.z_min;
        range.zMax = reply.z_max;
    }
    return status;
}

dinrail::Status DinRail2DProfileSensorNWCYarp::getProfile(dinrail::VectorProxy<double>::Ref x,
                                                          dinrail::VectorProxy<double>::Ref z,
                                                          dinrail::VectorProxy<double>::Ref intensity,
                                                          dinrail::Stamp& stamp)
{
    std::lock_guard<std::mutex> lock(m_dataMutex);
    if (!m_dataReceived)
    {
        return dinrail::Status(dinrail::StatusCode::Unavailable);
    }
    if (isLastDataTooOld())
    {
        return dinrail::Status(dinrail::StatusCode::DeadlineExceeded);
    }

    const auto status = fromWire(m_lastData.profile_status_code);
    if (!status.ok())
    {
        return status;
    }
    if (m_lastData.x.size() != m_lastData.z.size()
        || m_lastData.x.size() != m_lastData.intensity.size())
    {
        yCError(PROFILESENSOR_NWC) << "Received profile X/Z/intensity vectors have different sizes";
        return dinrail::Status(dinrail::StatusCode::DataLoss);
    }

    const auto size = static_cast<dinrail::VectorProxy<double>::index_type>(m_lastData.x.size());
    if ((x.size() != size && !x.resizeVector(size)) || (z.size() != size && !z.resizeVector(size))
        || (intensity.size() != size && !intensity.resizeVector(size)))
    {
        return dinrail::Status(dinrail::StatusCode::InvalidArgument);
    }
    std::copy(m_lastData.x.begin(), m_lastData.x.end(), x.begin());
    std::copy(m_lastData.z.begin(), m_lastData.z.end(), z.begin());
    std::copy(m_lastData.intensity.begin(), m_lastData.intensity.end(), intensity.begin());

    stamp.time = std::chrono::nanoseconds(m_lastData.timestamp_ns);
    stamp.sequenceNumber = m_lastData.sequence_number;
    return dinrail::OkStatus();
}

dinrail::Status DinRail2DProfileSensorNWCYarp::startAcquisition()
{
    std::lock_guard<std::mutex> lock(m_rpcMutex);
    return fromWire(m_rpc.startAcquisitionRPC().status_code);
}

dinrail::Status DinRail2DProfileSensorNWCYarp::stopAcquisition()
{
    std::lock_guard<std::mutex> lock(m_rpcMutex);
    return fromWire(m_rpc.stopAcquisitionRPC().status_code);
}

dinrail::Status DinRail2DProfileSensorNWCYarp::getAcquisitionState(
    dinrail::ProfileSensorAcquisitionState& state)
{
    std::lock_guard<std::mutex> lock(m_rpcMutex);
    const auto reply = m_rpc.getAcquisitionStateRPC();
    const auto status = fromWire(reply.status_code);
    if (status.ok())
    {
        state = reply.acquiring ? dinrail::ProfileSensorAcquisitionState::Acquiring
                                : dinrail::ProfileSensorAcquisitionState::Stopped;
    }
    return status;
}
