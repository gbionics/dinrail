#include "DrBatteryNWCYarp.h"
#include "DrBatteryNWSYarp.h"

#include <yarp/dev/Drivers.h>
#include <yarp/dev/PolyDriver.h>
#include <yarp/os/Network.h>
#include <yarp/os/Property.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <limits>
#include <span>
#include <thread>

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
    bool open(yarp::os::Searchable& config) override
    {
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
    bool m_failEvents{false};
};

template <typename Predicate> bool waitUntil(Predicate predicate)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (predicate())
        {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    return predicate();
}

bool hasVoltage(DrBatteryNwcYarp& client)
{
    double voltage = 0.0;
    return client.getBatteryVoltage(voltage).ok();
}

} // namespace

TEST_CASE("Battery NWC reads measurements, cells, events and info from the battery NWS",
          "[yarp][battery]")
{
    LocalNetwork network;
    yarp::dev::Drivers::factory().add(
        new yarp::dev::DriverCreatorOf<TestBattery>("test_dr_battery_nwc", "", "TestBattery"));
    yarp::os::Property driverConfig;
    driverConfig.put("device", "test_dr_battery_nwc");
    yarp::dev::PolyDriver battery(driverConfig);
    REQUIRE(battery.isValid());

    DrBatteryNwcYarp client;
    double voltage = 0.0;
    REQUIRE(client.getBatteryVoltage(voltage).code() == dinrail::StatusCode::Unavailable);
    std::array<dinrail::BatteryEvent, 1> unreadEvents{};
    REQUIRE(client.getBatteryLatestEvents(unreadEvents).code() == dinrail::StatusCode::Unavailable);

    DrBatteryNwsYarp server;
    yarp::os::Property serverConfig;
    serverConfig.put("name", "/test/battery/nwc");
    serverConfig.put("event_capacity", 4);
    REQUIRE(server.open(serverConfig));
    REQUIRE(server.attach(&battery));

    yarp::os::Property clientConfig;
    clientConfig.put("remote", "/test/battery/nwc");
    clientConfig.put("local", "/test/battery/nwc/client");
    clientConfig.put("timeout", 0.5);
    REQUIRE(client.open(clientConfig));
    REQUIRE(waitUntil([&] { return hasVoltage(client); }));

    REQUIRE(client.getBatteryVoltage(voltage).ok());
    REQUIRE(voltage == 48.0);
    double current = 0.0;
    REQUIRE(client.getBatteryCurrent(current).ok());
    REQUIRE(current == 2.5);
    double charge = 0.0;
    REQUIRE(client.getBatteryCharge(charge).ok());
    REQUIRE(charge == 76.0);
    double temperature = 0.0;
    REQUIRE(client.getBatteryTemperature(temperature).ok());
    REQUIRE(temperature == 24.0);
    dinrail::BatteryStatus status = dinrail::BatteryStatus::GeneralError;
    REQUIRE(client.getBatteryStatus(status).ok());
    REQUIRE(status == dinrail::BatteryStatus::OkInUse);

    std::vector<double> cells;
    REQUIRE(client.getBatteryCellsVoltage(cells).ok());
    REQUIRE(cells == std::vector<double>{3.9, 4.0});

    std::vector<dinrail::BatteryEvent> events(5);
    REQUIRE(waitUntil([&] { return client.getBatteryLatestEvents(events).ok(); }));
    REQUIRE(events.size() == 2);
    REQUIRE(events[0].timestamp == std::chrono::nanoseconds{1730000000000000001LL});
    REQUIRE(events[0].code == 4294967295U);
    REQUIRE(events[1].timestamp == std::chrono::nanoseconds{1730000000000000000LL});
    REQUIRE(events[1].code == 1U);

    std::string info;
    REQUIRE(client.getBatteryInfo(info).ok());
    REQUIRE(info == "Test battery");

    REQUIRE(server.detach());
    REQUIRE(client.getBatteryStatus(status).code() == dinrail::StatusCode::FailedPrecondition);
    REQUIRE(status == dinrail::BatteryStatus::OkInUse);
    REQUIRE(waitUntil([&] {
        return !hasVoltage(client)
               && client.getBatteryVoltage(voltage).code() == dinrail::StatusCode::DeadlineExceeded;
    }));
    REQUIRE(client.getBatteryLatestEvents(events).code() == dinrail::StatusCode::DeadlineExceeded);

    REQUIRE(client.close());
    REQUIRE(server.close());
}

TEST_CASE("Battery NWC reports the battery events error", "[yarp][battery]")
{
    LocalNetwork network;
    yarp::dev::Drivers::factory().add(
        new yarp::dev::DriverCreatorOf<TestBattery>("test_dr_battery_nwc_fail", "", "TestBattery"));
    yarp::os::Property driverConfig;
    driverConfig.put("device", "test_dr_battery_nwc_fail");
    driverConfig.put("fail_events", true);
    yarp::dev::PolyDriver battery(driverConfig);
    REQUIRE(battery.isValid());

    DrBatteryNwsYarp server;
    yarp::os::Property serverConfig;
    serverConfig.put("name", "/test/battery/nwc/failure");
    REQUIRE(server.open(serverConfig));
    REQUIRE(server.attach(&battery));

    DrBatteryNwcYarp client;
    yarp::os::Property clientConfig;
    clientConfig.put("remote", "/test/battery/nwc/failure");
    clientConfig.put("local", "/test/battery/nwc/failure/client");
    REQUIRE(client.open(clientConfig));
    REQUIRE(waitUntil([&] { return hasVoltage(client); }));

    // The server publishes events every period, so they have been received after this delay.
    std::this_thread::sleep_for(std::chrono::milliseconds{200});
    std::vector<dinrail::BatteryEvent> events(3);
    REQUIRE(client.getBatteryLatestEvents(events).code() == dinrail::StatusCode::Unavailable);
    REQUIRE(events.size() == 3);

    REQUIRE(client.close());
    REQUIRE(server.close());
}

TEST_CASE("Battery NWC rejects invalid configuration", "[yarp][battery]")
{
    LocalNetwork network;
    DrBatteryNwcYarp client;
    yarp::os::Property config;
    REQUIRE_FALSE(client.open(config));
    config.put("remote", "relative");
    config.put("local", "/test/battery/nwc/invalid");
    REQUIRE_FALSE(client.open(config));
    config.put("remote", "/test/battery/nwc/missing");
    config.put("timeout", std::numeric_limits<double>::quiet_NaN());
    REQUIRE_FALSE(client.open(config));
    config.put("timeout", -1.0);
    REQUIRE_FALSE(client.open(config));
    config.put("timeout", 1.0);
    REQUIRE_FALSE(client.open(config));
    REQUIRE(client.close());
}
