// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "DrBatteryNWCYarp.h"

#include <yarp/os/LogComponent.h>
#include <yarp/os/LogStream.h>
#include <yarp/os/Network.h>
#include <yarp/os/Time.h>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace
{
YARP_LOG_COMPONENT(BATTERY_NWC, "dinrail.devices.dr_battery_nwc_yarp")

dinrail::Status fromWire(std::int32_t code)
{
    return dinrail::Status(static_cast<dinrail::StatusCode>(code));
}

bool getRequiredString(yarp::os::Searchable& config, const std::string& key, std::string& value)
{
    if (!config.check(key) || !config.find(key).isString())
    {
        yCError(BATTERY_NWC) << "Missing required string parameter" << key;
        return false;
    }
    value = config.find(key).asString();
    if (value.empty() || value[0] != '/')
    {
        yCError(BATTERY_NWC) << "Parameter" << key << "must start with '/', got" << value;
        return false;
    }
    return true;
}

} // namespace

DrBatteryNwcYarp::~DrBatteryNwcYarp()
{
    close();
}

bool DrBatteryNwcYarp::open(yarp::os::Searchable& config)
{
    if (m_opened)
    {
        yCError(BATTERY_NWC) << "Device is already open";
        return false;
    }

    std::string remote;
    std::string local;
    if (!getRequiredString(config, "remote", remote) || !getRequiredString(config, "local", local))
    {
        return false;
    }
    const std::string carrier = config.check("carrier", yarp::os::Value("tcp")).asString();
    const auto timeoutValue = config.check("timeout", yarp::os::Value(1.0));
    if (!timeoutValue.isFloat64() && !timeoutValue.isInt32())
    {
        yCError(BATTERY_NWC) << "Parameter timeout must be a number";
        return false;
    }
    m_timeout = timeoutValue.asFloat64();
    if (!std::isfinite(m_timeout) || m_timeout <= 0.0)
    {
        yCError(BATTERY_NWC) << "Parameter timeout must be a positive finite number";
        return false;
    }

    const std::string localDataPortName = local + "/data:i";
    const std::string localEventsPortName = local + "/events:i";
    const std::string localRpcPortName = local + "/rpc:o";
    const std::string remoteDataPortName = remote + "/data:o";
    const std::string remoteEventsPortName = remote + "/events:o";
    const std::string remoteRpcPortName = remote + "/rpc:i";

    if (!m_dataPort.open(localDataPortName))
    {
        yCError(BATTERY_NWC) << "Failed to open port" << localDataPortName;
        return false;
    }
    if (!m_eventsPort.open(localEventsPortName))
    {
        yCError(BATTERY_NWC) << "Failed to open port" << localEventsPortName;
        close();
        return false;
    }
    if (!m_rpcPort.open(localRpcPortName))
    {
        yCError(BATTERY_NWC) << "Failed to open port" << localRpcPortName;
        close();
        return false;
    }

    if (!yarp::os::Network::connect(remoteDataPortName, localDataPortName, carrier))
    {
        yCError(BATTERY_NWC) << "Failed to connect" << remoteDataPortName << "to"
                             << localDataPortName << "with carrier" << carrier;
        close();
        return false;
    }
    if (!yarp::os::Network::connect(remoteEventsPortName, localEventsPortName, carrier))
    {
        yCError(BATTERY_NWC) << "Failed to connect" << remoteEventsPortName << "to"
                             << localEventsPortName << "with carrier" << carrier;
        close();
        return false;
    }
    if (!yarp::os::Network::connect(localRpcPortName, remoteRpcPortName))
    {
        yCError(BATTERY_NWC) << "Failed to connect" << localRpcPortName << "to"
                             << remoteRpcPortName;
        close();
        return false;
    }

    if (!m_rpc.yarp().attachAsClient(m_rpcPort))
    {
        yCError(BATTERY_NWC) << "Failed to attach RPC client to port" << localRpcPortName;
        close();
        return false;
    }
    if (!m_rpc.checkProtocolVersion())
    {
        yCError(BATTERY_NWC) << "Protocol version mismatch with" << remoteRpcPortName;
        close();
        return false;
    }

    m_dataPort.useCallback(*this);
    m_eventsPort.useCallback(*this);
    m_opened = true;
    return true;
}

bool DrBatteryNwcYarp::close()
{
    m_dataPort.disableCallback();
    m_dataPort.interrupt();
    m_dataPort.close();
    m_eventsPort.disableCallback();
    m_eventsPort.interrupt();
    m_eventsPort.close();
    m_rpcPort.interrupt();
    m_rpcPort.close();
    m_opened = false;
    return true;
}

void DrBatteryNwcYarp::onRead(yarp::os::Bottle& data)
{
    const auto* cellsList = data.size() == 5 ? data.get(4).asList() : nullptr;
    if (cellsList == nullptr || !data.get(0).isFloat64() || !data.get(1).isFloat64()
        || !data.get(2).isInt32() || !data.get(3).isFloat64())
    {
        yCError(BATTERY_NWC) << "Malformed battery data message" << data.toString();
        return;
    }
    const auto charge = data.get(2).asInt32();
    if (charge < 0 || charge > 100)
    {
        yCError(BATTERY_NWC) << "Battery charge out of range in data message:" << charge;
        return;
    }

    std::vector<double> cells;
    cells.reserve(cellsList->size());
    for (std::size_t i = 0; i < cellsList->size(); ++i)
    {
        if (!cellsList->get(i).isFloat64())
        {
            yCError(BATTERY_NWC) << "Malformed cell voltage in data message" << data.toString();
            return;
        }
        cells.push_back(cellsList->get(i).asFloat64());
    }

    const double now = yarp::os::Time::now();
    std::lock_guard<std::mutex> lock(m_mutex);
    m_voltage = data.get(0).asFloat64();
    m_current = data.get(1).asFloat64();
    m_charge = static_cast<double>(charge);
    m_temperature = data.get(3).asFloat64();
    m_cellsVoltage = std::move(cells);
    m_lastDataTime = now;
    m_dataReceived = true;
}

void DrBatteryNwcYarp::onRead(dinrail::BatteryYARPEvents& data)
{
    const double now = yarp::os::Time::now();
    std::lock_guard<std::mutex> lock(m_mutex);
    m_eventsStatusCode = data.status_code;
    m_events.clear();
    if (data.status_code == static_cast<std::int32_t>(dinrail::StatusCode::Ok))
    {
        m_events.reserve(data.events.size());
        for (const auto& event : data.events)
        {
            m_events.push_back(dinrail::BatteryEvent{std::chrono::nanoseconds(event.timestamp_ns),
                                                     static_cast<std::uint32_t>(event.code)});
        }
    }
    m_lastEventsTime = now;
    m_eventsReceived = true;
}

dinrail::Status DrBatteryNwcYarp::checkDataFreshness() const
{
    if (!m_dataReceived)
    {
        return dinrail::Status(dinrail::StatusCode::Unavailable);
    }
    if (yarp::os::Time::now() - m_lastDataTime > m_timeout)
    {
        return dinrail::Status(dinrail::StatusCode::DeadlineExceeded);
    }
    return dinrail::OkStatus();
}

dinrail::Status DrBatteryNwcYarp::checkEventsFreshness() const
{
    if (!m_eventsReceived)
    {
        return dinrail::Status(dinrail::StatusCode::Unavailable);
    }
    if (yarp::os::Time::now() - m_lastEventsTime > m_timeout)
    {
        return dinrail::Status(dinrail::StatusCode::DeadlineExceeded);
    }
    return dinrail::OkStatus();
}

dinrail::Status DrBatteryNwcYarp::getBatteryVoltage(double& voltage)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto status = checkDataFreshness();
    if (status.ok())
    {
        voltage = m_voltage;
    }
    return status;
}

dinrail::Status DrBatteryNwcYarp::getBatteryCurrent(double& current)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto status = checkDataFreshness();
    if (status.ok())
    {
        current = m_current;
    }
    return status;
}

dinrail::Status DrBatteryNwcYarp::getBatteryCharge(double& charge)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto status = checkDataFreshness();
    if (status.ok())
    {
        charge = m_charge;
    }
    return status;
}

dinrail::Status DrBatteryNwcYarp::getBatteryStatus(dinrail::BatteryStatus& batteryStatus)
{
    std::lock_guard<std::mutex> lock(m_rpcMutex);
    const auto reply = m_rpc.getBatteryStatus();
    const auto status = fromWire(reply.status_code);
    if (status.ok())
    {
        if (reply.battery_status < static_cast<int>(dinrail::BatteryStatus::OkStandby)
            || reply.battery_status > static_cast<int>(dinrail::BatteryStatus::CriticalWarning))
        {
            yCError(BATTERY_NWC) << "Invalid battery status received:" << reply.battery_status;
            return dinrail::Status(dinrail::StatusCode::DataLoss);
        }
        batteryStatus = static_cast<dinrail::BatteryStatus>(reply.battery_status);
    }
    return status;
}

dinrail::Status DrBatteryNwcYarp::getBatteryTemperature(double& temperature)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto status = checkDataFreshness();
    if (status.ok())
    {
        temperature = m_temperature;
    }
    return status;
}

dinrail::Status DrBatteryNwcYarp::getBatteryInfo(std::string& batteryInfo)
{
    std::lock_guard<std::mutex> lock(m_rpcMutex);
    const auto reply = m_rpc.getBatteryInfo();
    const auto status = fromWire(reply.status_code);
    if (status.ok())
    {
        batteryInfo = reply.info;
    }
    return status;
}

dinrail::Status
DrBatteryNwcYarp::getBatteryCellsVoltage(dinrail::VectorProxy<double>::Ref cellVoltages)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto status = checkDataFreshness();
    if (!status.ok())
    {
        return status;
    }
    const auto size = static_cast<dinrail::VectorProxy<double>::index_type>(m_cellsVoltage.size());
    if (cellVoltages.size() != size && !cellVoltages.resizeVector(size))
    {
        return dinrail::Status(dinrail::StatusCode::InvalidArgument);
    }
    std::copy(m_cellsVoltage.begin(), m_cellsVoltage.end(), cellVoltages.begin());
    return dinrail::OkStatus();
}

dinrail::Status
DrBatteryNwcYarp::getBatteryLatestEvents(dinrail::VectorProxy<dinrail::BatteryEvent>::Ref events)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto status = checkEventsFreshness();
    if (!status.ok())
    {
        return status;
    }
    const auto serverStatus = fromWire(m_eventsStatusCode);
    if (!serverStatus.ok())
    {
        return serverStatus;
    }
    const auto count = std::min(static_cast<std::size_t>(events.size()), m_events.size());
    const auto newSize
        = static_cast<dinrail::VectorProxy<dinrail::BatteryEvent>::index_type>(count);
    if (events.size() != newSize && !events.resizeVector(newSize))
    {
        return dinrail::Status(dinrail::StatusCode::InvalidArgument);
    }
    std::copy_n(m_events.begin(), count, events.begin());
    return dinrail::OkStatus();
}
