#include "DrBatteryNWSYarp.h"

#include <yarp/dev/Drivers.h>
#include <yarp/dev/PolyDriver.h>
#include <yarp/os/Network.h>
#include <yarp/os/Property.h>
#include <yarp/os/RpcClient.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <limits>

namespace
{

class LocalNetwork
{
public:
    LocalNetwork()
    {
        yarp::os::Network::setLocalMode(true);
    }
    ~LocalNetwork()
    {
        yarp::os::Network::setLocalMode(false);
    }

private:
    yarp::os::Network m_network;
};

class TestBattery final : public yarp::dev::DeviceDriver, public dinrail::IBattery
{
public:
    std::atomic<int> infoRequests{0};

    bool open(yarp::os::Searchable& config) override
    {
        m_failCurrent = config.check("fail_current");
        m_failEvents = config.check("fail_events");
        return true;
    }
    bool close() override
    {
        return true;
    }

    dinrail::Status getBatteryVoltage(double& voltage) override
    {
        voltage = 48.0;
        return dinrail::OkStatus();
    }

    dinrail::Status getBatteryCurrent(double& current) override
    {
        if (m_failCurrent)
        {
            return dinrail::Status{dinrail::StatusCode::Unavailable};
        }
        current = 2.5;
        return dinrail::OkStatus();
    }

    dinrail::Status getBatteryCharge(double& charge) override
    {
        charge = 75.6;
        return dinrail::OkStatus();
    }

    dinrail::Status getBatteryStatus(dinrail::BatteryStatus& status) override
    {
        status = dinrail::BatteryStatus::OkInUse;
        return dinrail::OkStatus();
    }

    dinrail::Status getBatteryTemperature(double& temperature) override
    {
        temperature = 24.0;
        return dinrail::OkStatus();
    }

    dinrail::Status getBatteryInfo(std::string& info) override
    {
        ++infoRequests;
        info = "Test battery";
        return dinrail::OkStatus();
    }

    dinrail::Status getBatteryCellsVoltage(dinrail::VectorProxy<double>::Ref cells) override
    {
        std::array<double, 2> voltages{3.9, 4.0};
        return cells.clone(std::span<double>(voltages))
                   ? dinrail::OkStatus()
                   : dinrail::Status{dinrail::StatusCode::ResourceExhausted};
    }

    dinrail::Status
    getBatteryLatestEvents(dinrail::VectorProxy<dinrail::BatteryEvent>::Ref events) override
    {
        if (m_failEvents)
        {
            return dinrail::Status{dinrail::StatusCode::Unavailable};
        }
        const std::array<dinrail::BatteryEvent, 2> latest{{
            {std::chrono::nanoseconds{1730000000000000001LL}, 4294967295U},
            {std::chrono::nanoseconds{1730000000000000000LL}, 1U},
        }};
        const auto count = std::min(events.size(), static_cast<std::ptrdiff_t>(latest.size()));
        if (!events.resizeVector(count))
        {
            return dinrail::Status{dinrail::StatusCode::ResourceExhausted};
        }
        std::copy_n(latest.begin(), count, events.begin());
        return dinrail::OkStatus();
    }

private:
    bool m_failCurrent{false};
    bool m_failEvents{false};
};

class SnapshotInput final : public yarp::os::BufferedPort<yarp::os::Bottle>
{
public:
    ~SnapshotInput() override
    {
        close();
    }

    void onRead(yarp::os::Bottle& data) override
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_snapshot = data;
        m_received = true;
        m_ready.notify_one();
    }

    bool receive(yarp::os::Bottle& data)
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        if (!m_ready.wait_for(lock, std::chrono::seconds{5}, [this] { return m_received; }))
        {
            return false;
        }
        data = m_snapshot;
        return true;
    }

private:
    std::mutex m_mutex;
    std::condition_variable m_ready;
    yarp::os::Bottle m_snapshot;
    bool m_received{false};
};

class EventsInput final : public yarp::os::BufferedPort<dinrail::BatteryYARPEvents>
{
public:
    ~EventsInput() override
    {
        close();
    }

    void onRead(dinrail::BatteryYARPEvents& data) override
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_snapshot = data;
        m_received = true;
        m_ready.notify_one();
    }

    bool receive(dinrail::BatteryYARPEvents& data)
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        if (!m_ready.wait_for(lock, std::chrono::seconds{5}, [this] { return m_received; }))
        {
            return false;
        }
        data = m_snapshot;
        return true;
    }

private:
    std::mutex m_mutex;
    std::condition_variable m_ready;
    dinrail::BatteryYARPEvents m_snapshot;
    bool m_received{false};
};

} // namespace

TEST_CASE("Battery NWS forwards and streams every battery field", "[yarp][battery]")
{
    LocalNetwork network;
    yarp::dev::Drivers::factory().add(
        new yarp::dev::DriverCreatorOf<TestBattery>("test_dr_battery_nws", "", "TestBattery"));

    yarp::os::Property driverConfig;
    driverConfig.put("device", "test_dr_battery_nws");
    yarp::dev::PolyDriver battery(driverConfig);
    REQUIRE(battery.isValid());
    TestBattery* implementation = nullptr;
    REQUIRE(battery.view(implementation));
    REQUIRE(implementation != nullptr);

    SnapshotInput input;
    input.useCallback();
    REQUIRE(input.open("/test/battery/reader:i"));
    EventsInput eventsInput;
    eventsInput.useCallback();
    REQUIRE(eventsInput.open("/test/battery/events/reader:i"));

    DrBatteryNwsYarp wrapper;
    double voltage = 0.0;
    REQUIRE(wrapper.getBatteryVoltage(voltage).code() == dinrail::StatusCode::FailedPrecondition);
    REQUIRE_FALSE(wrapper.attach(&battery));

    yarp::os::Property config;
    config.put("name", "/test/battery");
    config.put("event_capacity", 1);
    REQUIRE(wrapper.open(config));
    yarp::os::RpcClient rpcPort;
    REQUIRE(rpcPort.open("/test/battery/rpc:o"));
    dinrail::BatteryYARPRPC rpc;
    REQUIRE(rpc.yarp().attachAsClient(rpcPort));
    REQUIRE(yarp::os::Network::connect(rpcPort.getName(), "/test/battery/rpc:i"));
    const auto detachedInfo = rpc.getBatteryInfo();
    REQUIRE(detachedInfo.status_code == static_cast<int>(dinrail::StatusCode::FailedPrecondition));
    REQUIRE(detachedInfo.info.empty());
    REQUIRE(rpc.getBatteryStatus().status_code
            == static_cast<int>(dinrail::StatusCode::FailedPrecondition));
    REQUIRE_FALSE(wrapper.attach(nullptr));
    REQUIRE(yarp::os::Network::connect("/test/battery/data:o", "/test/battery/reader:i"));
    REQUIRE(yarp::os::Network::connect("/test/battery/events:o", "/test/battery/events/reader:i"));
    REQUIRE(wrapper.attach(&battery));
    REQUIRE_FALSE(wrapper.attach(&battery));
    REQUIRE(wrapper.getBatteryVoltage(voltage).ok());
    REQUIRE(voltage == 48.0);

    yarp::os::Bottle snapshot;
    REQUIRE(input.receive(snapshot));
    REQUIRE(snapshot.size() == 5);
    REQUIRE(snapshot.get(0).isFloat64());
    REQUIRE(snapshot.get(0).asFloat64() == 48.0);
    REQUIRE(snapshot.get(1).isFloat64());
    REQUIRE(snapshot.get(1).asFloat64() == 2.5);
    REQUIRE(snapshot.get(2).isInt32());
    REQUIRE(snapshot.get(2).asInt32() == 76);
    REQUIRE(snapshot.get(3).isFloat64());
    REQUIRE(snapshot.get(3).asFloat64() == 24.0);
    REQUIRE(implementation->infoRequests.load() == 0);
    const auto info = rpc.getBatteryInfo();
    REQUIRE(info.status_code == static_cast<int>(dinrail::StatusCode::Ok));
    REQUIRE(info.info == "Test battery");
    const auto status = rpc.getBatteryStatus();
    REQUIRE(status.status_code == static_cast<int>(dinrail::StatusCode::Ok));
    REQUIRE(status.battery_status == static_cast<int>(dinrail::BatteryStatus::OkInUse));
    REQUIRE(implementation->infoRequests.load() == 1);

    const auto* cells = snapshot.get(4).asList();
    REQUIRE(cells != nullptr);
    REQUIRE(cells->size() == 2);
    REQUIRE(cells->get(0).isFloat64());
    REQUIRE(cells->get(0).asFloat64() == 3.9);
    REQUIRE(cells->get(1).isFloat64());
    REQUIRE(cells->get(1).asFloat64() == 4.0);

    dinrail::BatteryYARPEvents eventData;
    REQUIRE(eventsInput.receive(eventData));
    REQUIRE(eventData.status_code == static_cast<int>(dinrail::StatusCode::Ok));
    REQUIRE(eventData.events.size() == 1);
    REQUIRE(eventData.events[0].timestamp_ns == 1730000000000000001LL);
    REQUIRE(eventData.events[0].code == 4294967295LL);

    REQUIRE(wrapper.detach());
    REQUIRE(wrapper.getBatteryVoltage(voltage).code() == dinrail::StatusCode::FailedPrecondition);
    REQUIRE(rpc.getBatteryInfo().status_code
            == static_cast<int>(dinrail::StatusCode::FailedPrecondition));
    REQUIRE(wrapper.close());
}

TEST_CASE("Battery NWS does not publish invalid measurements", "[yarp][battery]")
{
    LocalNetwork network;
    yarp::dev::Drivers::factory().add(
        new yarp::dev::DriverCreatorOf<TestBattery>("test_dr_battery_fail", "", "TestBattery"));

    yarp::os::Property driverConfig;
    driverConfig.put("device", "test_dr_battery_fail");
    driverConfig.put("fail_current", true);
    driverConfig.put("fail_events", true);
    yarp::dev::PolyDriver battery(driverConfig);
    REQUIRE(battery.isValid());

    yarp::os::BufferedPort<yarp::os::Bottle> input;
    REQUIRE(input.open("/test/battery/failure/reader:i"));
    EventsInput eventsInput;
    eventsInput.useCallback();
    REQUIRE(eventsInput.open("/test/battery/failure/events/reader:i"));

    DrBatteryNwsYarp wrapper;
    yarp::os::Property config;
    config.put("name", "/test/battery/failure");
    REQUIRE(wrapper.open(config));
    REQUIRE(yarp::os::Network::connect("/test/battery/failure/data:o", input.getName()));
    REQUIRE(yarp::os::Network::connect("/test/battery/failure/events:o", eventsInput.getName()));
    REQUIRE(wrapper.attach(&battery));

    dinrail::BatteryYARPEvents eventData;
    REQUIRE(eventsInput.receive(eventData));
    REQUIRE(eventData.status_code == static_cast<int>(dinrail::StatusCode::Unavailable));
    REQUIRE(eventData.events.empty());
    REQUIRE(input.read(false) == nullptr);
    REQUIRE(wrapper.close());
}

TEST_CASE("Battery NWS rejects invalid configuration", "[yarp][battery]")
{
    LocalNetwork network;
    DrBatteryNwsYarp wrapper;
    yarp::os::Property config;
    REQUIRE_FALSE(wrapper.open(config));
    config.put("name", "relative");
    REQUIRE_FALSE(wrapper.open(config));
    config.put("name", "/test/battery/invalid");
    config.put("period", std::numeric_limits<double>::quiet_NaN());
    REQUIRE_FALSE(wrapper.open(config));
    config.put("period", -1.0);
    REQUIRE_FALSE(wrapper.open(config));
    config.put("period", 0.02);
    config.put("event_capacity", -1);
    REQUIRE_FALSE(wrapper.open(config));
    config.put("event_capacity", 0);
    REQUIRE(wrapper.open(config));
    REQUIRE_FALSE(wrapper.open(config));
    REQUIRE(wrapper.close());
}
