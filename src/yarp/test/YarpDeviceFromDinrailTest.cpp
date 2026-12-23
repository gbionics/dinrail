// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include <DrBatteryFakeYarp.h>

#include <catch2/catch_test_macros.hpp>

#include <dinrail/IBattery.h>
#include <dinrail/YarpBatteryAdapters.h>
#include <dinrail/YarpDeviceFromDinrail.h>

#include <yarp/dev/ControlBoardInterfaces.h>
#include <yarp/dev/IBattery.h>
#include <yarp/dev/PolyDriver.h>
#include <yarp/os/Property.h>

#include <chrono>
#include <vector>

TEST_CASE("A YARP bridge can expose the complete dinrail battery interface")
{
    dinrail::YarpDeviceFromDinrail<
        dinrail::InterfaceAdapter<dinrail::IBattery, dinrail::IBattery>,
        dinrail::InterfaceAdapter<yarp::dev::IBattery, dinrail::IBattery>> wrapper;
    yarp::os::Property config;
    config.put("device", "dr_battery_fake");
    REQUIRE(wrapper.open(config));

    dinrail::IBatterySimulation* simulation = nullptr;
    REQUIRE(wrapper.device().view(simulation));
    std::vector<double> expectedCells{3.8, 3.9};
    REQUIRE(simulation->setBatteryCellsVoltage(expectedCells).ok());
    std::vector<dinrail::BatteryEvent> expectedEvents{{std::chrono::nanoseconds{123}, 42}};
    REQUIRE(simulation->setBatteryEvents(expectedEvents).ok());
    dinrail::IBattery* battery = nullptr;
    REQUIRE(wrapper.view(battery));
    std::vector<double> cells;
    REQUIRE(battery->getBatteryCellsVoltage(cells).ok());
    REQUIRE(cells == expectedCells);
    std::vector<dinrail::BatteryEvent> events(2);
    REQUIRE(battery->getBatteryLatestEvents(events).ok());
    REQUIRE(events.size() == 1);
    REQUIRE(events[0].timestamp == std::chrono::nanoseconds{123});
    REQUIRE(events[0].code == 42);
    REQUIRE(wrapper.close());
}

TEST_CASE("YarpDeviceFromDinrail exposes selected adapters")
{
    DrBatteryFakeYarp wrapper;
    yarp::os::Property config;
    config.put("device", "dr_battery_fake");
    REQUIRE(wrapper.open(config));

    dinrail::IBatterySimulation* simulation = nullptr;
    REQUIRE(wrapper.device().view(simulation));
    REQUIRE(simulation != nullptr);
    REQUIRE(simulation->setBatteryVoltage(48.0).ok());

    yarp::dev::IBattery* battery = nullptr;
    REQUIRE(wrapper.view(battery));
    REQUIRE(battery != nullptr);
    double voltage = 0.0;
    REQUIRE(battery->getBatteryVoltage(voltage));
    REQUIRE(voltage == 48.0);

    yarp::dev::IEncoders* unsupported = nullptr;
    REQUIRE_FALSE(wrapper.view(unsupported));

    REQUIRE(wrapper.close());
    REQUIRE_FALSE(wrapper.device().isValid());
}

TEST_CASE("YarpDeviceFromDinrail can reopen its native device")
{
    DrBatteryFakeYarp wrapper;
    yarp::os::Property config;
    config.put("device", "dr_battery_fake");
    REQUIRE(wrapper.open(config));
    REQUIRE(wrapper.close());
    REQUIRE(wrapper.open(config));

    yarp::dev::IBattery* battery = nullptr;
    REQUIRE(wrapper.view(battery));
    REQUIRE(battery != nullptr);
    REQUIRE(wrapper.close());
}

#ifdef DINRAIL_HAS_YARP_BATTERY_WRAPPER
TEST_CASE("A YarpDeviceFromDinrail wrapper loads as an installed YARP plugin")
{
    yarp::os::Property config;
    config.put("device", "dr_battery_fake");
    yarp::dev::PolyDriver driver;
    REQUIRE(driver.open(config));

    yarp::dev::IBattery* battery = nullptr;
    REQUIRE(driver.view(battery));
    REQUIRE(battery != nullptr);

    yarp::dev::IEncoders* unsupported = nullptr;
    REQUIRE_FALSE(driver.view(unsupported));
    REQUIRE(driver.close());
}
#endif
