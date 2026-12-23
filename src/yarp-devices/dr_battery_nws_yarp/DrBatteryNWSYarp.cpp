#include "DrBatteryNWSYarp.h"

#include <yarp/dev/PolyDriver.h>
#include <yarp/os/Stamp.h>
#include <yarp/os/Time.h>
#include <yarp/os/Value.h>

#include <cmath>

DrBatteryNwsYarp::DrBatteryNwsYarp()
    : yarp::os::PeriodicThread(0.02)
{
}

DrBatteryNwsYarp::~DrBatteryNwsYarp()
{
    close();
}

bool DrBatteryNwsYarp::open(yarp::os::Searchable& config)
{
    if (m_opened || !config.check("name") || !config.find("name").isString())
    {
        return false;
    }
    const auto name = config.find("name").asString();
    if (name.empty() || name.front() != '/')
    {
        return false;
    }
    const auto periodValue = config.check("period", yarp::os::Value(0.02));
    if (!periodValue.isFloat64() && !periodValue.isInt32())
    {
        return false;
    }
    const double period = periodValue.asFloat64();
    if (!std::isfinite(period) || period <= 0.0)
    {
        return false;
    }
    const auto capacity = config.check("event_capacity", yarp::os::Value(100));
    if (!capacity.isInt32() || capacity.asInt32() < 0)
    {
        return false;
    }
    m_eventCapacity = static_cast<std::size_t>(capacity.asInt32());
    setPeriod(period);
    if (!m_dataPort.open(name + "/data:o"))
    {
        return false;
    }
    if (!m_eventsPort.open(name + "/events:o"))
    {
        m_dataPort.close();
        return false;
    }
    if (!m_rpcPort.open(name + "/rpc:i"))
    {
        m_eventsPort.close();
        m_dataPort.close();
        return false;
    }
    if (!this->yarp().attachAsServer(m_rpcPort))
    {
        m_rpcPort.close();
        m_eventsPort.close();
        m_dataPort.close();
        return false;
    }
    m_opened = true;
    return true;
}

bool DrBatteryNwsYarp::close()
{
    detach();
    m_rpcPort.interrupt();
    m_rpcPort.close();
    m_dataPort.interrupt();
    m_dataPort.close();
    m_eventsPort.interrupt();
    m_eventsPort.close();
    m_opened = false;
    return true;
}

bool DrBatteryNwsYarp::attach(yarp::dev::PolyDriver* device)
{
    if (!m_opened || device == nullptr || !device->isValid())
    {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_battery != nullptr || !device->view(m_battery) || m_battery == nullptr)
        {
            return false;
        }
    }
    if (!start())
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_battery = nullptr;
        return false;
    }
    return true;
}

bool DrBatteryNwsYarp::detach()
{
    stop();
    std::lock_guard<std::mutex> lock(m_mutex);
    m_battery = nullptr;
    return true;
}

dinrail::Status DrBatteryNwsYarp::getBatteryVoltage(double& voltage)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_battery == nullptr)
    {
        return dinrail::Status{dinrail::StatusCode::FailedPrecondition};
    }
    return m_battery->getBatteryVoltage(voltage);
}

dinrail::Status DrBatteryNwsYarp::getBatteryCurrent(double& current)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_battery == nullptr)
    {
        return dinrail::Status{dinrail::StatusCode::FailedPrecondition};
    }
    return m_battery->getBatteryCurrent(current);
}

dinrail::Status DrBatteryNwsYarp::getBatteryCharge(double& charge)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_battery == nullptr)
    {
        return dinrail::Status{dinrail::StatusCode::FailedPrecondition};
    }
    return m_battery->getBatteryCharge(charge);
}

dinrail::Status DrBatteryNwsYarp::getBatteryStatus(dinrail::BatteryStatus& status)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_battery == nullptr)
    {
        return dinrail::Status{dinrail::StatusCode::FailedPrecondition};
    }
    return m_battery->getBatteryStatus(status);
}

dinrail::Status DrBatteryNwsYarp::getBatteryTemperature(double& temperature)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_battery == nullptr)
    {
        return dinrail::Status{dinrail::StatusCode::FailedPrecondition};
    }
    return m_battery->getBatteryTemperature(temperature);
}

dinrail::Status DrBatteryNwsYarp::getBatteryInfo(std::string& batteryInfo)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_battery == nullptr)
    {
        return dinrail::Status{dinrail::StatusCode::FailedPrecondition};
    }
    return m_battery->getBatteryInfo(batteryInfo);
}

dinrail::BatteryYARPInfo DrBatteryNwsYarp::getBatteryInfo()
{
    dinrail::BatteryYARPInfo reply;
    const auto status = getBatteryInfo(reply.info);
    reply.status_code = static_cast<std::int32_t>(status.code());
    if (!status.ok())
    {
        reply.info.clear();
    }
    return reply;
}

dinrail::BatteryYARPStatus DrBatteryNwsYarp::getBatteryStatus()
{
    dinrail::BatteryYARPStatus reply;
    dinrail::BatteryStatus value{};
    const auto status = getBatteryStatus(value);
    reply.status_code = static_cast<std::int32_t>(status.code());
    if (status.ok())
    {
        reply.battery_status = static_cast<std::int32_t>(value);
    }
    return reply;
}

dinrail::Status
DrBatteryNwsYarp::getBatteryCellsVoltage(dinrail::VectorProxy<double>::Ref cellVoltages)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_battery == nullptr)
    {
        return dinrail::Status{dinrail::StatusCode::FailedPrecondition};
    }
    return m_battery->getBatteryCellsVoltage(cellVoltages);
}

dinrail::Status
DrBatteryNwsYarp::getBatteryLatestEvents(dinrail::VectorProxy<dinrail::BatteryEvent>::Ref events)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_battery == nullptr)
    {
        return dinrail::Status{dinrail::StatusCode::FailedPrecondition};
    }
    return m_battery->getBatteryLatestEvents(events);
}

void DrBatteryNwsYarp::run()
{
    double voltage = 0.0;
    const auto voltageResult = getBatteryVoltage(voltage);
    double current = 0.0;
    const auto currentResult = getBatteryCurrent(current);
    double charge = 0.0;
    const auto chargeResult = getBatteryCharge(charge);
    double temperature = 0.0;
    const auto temperatureResult = getBatteryTemperature(temperature);
    std::vector<double> cells;
    const auto cellsResult = getBatteryCellsVoltage(cells);

    yarp::os::Stamp envelope;
    envelope.update(yarp::os::Time::now());

    if (voltageResult.ok() && currentResult.ok() && chargeResult.ok() && temperatureResult.ok()
        && cellsResult.ok() && std::isfinite(charge) && charge >= 0.0 && charge <= 100.0)
    {
        auto& data = m_dataPort.prepare();
        data.clear();
        data.addFloat64(voltage);
        data.addFloat64(current);
        data.addInt32(static_cast<std::int32_t>(std::lround(charge)));
        data.addFloat64(temperature);
        auto& values = data.addList();
        for (const double cellVoltage : cells)
        {
            values.addFloat64(cellVoltage);
        }
        m_dataPort.setEnvelope(envelope);
        m_dataPort.write();
    }

    std::vector<dinrail::BatteryEvent> events(m_eventCapacity);
    const auto eventsResult = getBatteryLatestEvents(events);
    auto& eventData = m_eventsPort.prepare();
    eventData.status_code = static_cast<std::int32_t>(eventsResult.code());
    eventData.events.clear();
    if (eventsResult.ok())
    {
        for (const auto& event : events)
        {
            dinrail::BatteryYARPEvent value;
            value.timestamp_ns = event.timestamp.count();
            value.code = static_cast<std::int64_t>(event.code);
            eventData.events.push_back(value);
        }
    }
    m_eventsPort.setEnvelope(envelope);
    m_eventsPort.write();
}
