// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_DRBATTERYNWCYARP_H
#define DINRAIL_DRBATTERYNWCYARP_H

#include <dinrail/BatteryYARPEvents.h>
#include <dinrail/BatteryYARPRPC.h>
#include <dinrail/IBattery.h>

#include <yarp/dev/DeviceDriver.h>
#include <yarp/os/Bottle.h>
#include <yarp/os/BufferedPort.h>
#include <yarp/os/Port.h>
#include <yarp/os/TypedReaderCallback.h>

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

// clang-format off
/**
 * @brief `dr_battery_nwc_yarp`: network wrapper client for dinrail::IBattery.
 *
 * Connects to the ports opened by `dr_battery_nws_yarp`.
 * Voltage, current, charge, temperature, and cell voltages are read from the `data:o` stream.
 * Latest events are read from the `events:o` stream. Battery info is requested over RPC.
 * The server does not publish the battery status, so getBatteryStatus returns Unimplemented.
 * Getters return Unavailable before the first message is received, and DeadlineExceeded
 * when the last message is older than `timeout`.
 *
 * | Parameter name | Type   | Units | Default Value | Required | Description                                                          |
 * |:--------------:|:------:|:-----:|:-------------:|:--------:|:--------------------------------------------------------------------:|
 * | remote         | string | -     | -             | Yes      | Prefix of the ports opened by the server (its `name` parameter)      |
 * | local          | string | -     | -             | Yes      | Prefix of the ports opened by this client                            |
 * | carrier        | string | -     | tcp           | No       | Carrier used for the streaming connections                           |
 * | timeout        | double | s     | 1.0           | No       | Age after which the last received data or events are too old        |
 */
// clang-format on
class DrBatteryNwcYarp final : public yarp::dev::DeviceDriver,
                               public dinrail::IBattery,
                               public yarp::os::TypedReaderCallback<yarp::os::Bottle>,
                               public yarp::os::TypedReaderCallback<dinrail::BatteryYARPEvents>
{
public:
    DrBatteryNwcYarp() = default;
    DrBatteryNwcYarp(const DrBatteryNwcYarp&) = delete;
    DrBatteryNwcYarp(DrBatteryNwcYarp&&) = delete;
    DrBatteryNwcYarp& operator=(const DrBatteryNwcYarp&) = delete;
    DrBatteryNwcYarp& operator=(DrBatteryNwcYarp&&) = delete;
    ~DrBatteryNwcYarp() override;

    // yarp::dev::DeviceDriver
    bool open(yarp::os::Searchable& config) override;
    bool close() override;

    // yarp::os::TypedReaderCallback
    using yarp::os::TypedReaderCallback<yarp::os::Bottle>::onRead;
    void onRead(yarp::os::Bottle& data) override;
    using yarp::os::TypedReaderCallback<dinrail::BatteryYARPEvents>::onRead;
    void onRead(dinrail::BatteryYARPEvents& data) override;

    // dinrail::IBattery
    dinrail::Status getBatteryVoltage(double& voltage) override;
    dinrail::Status getBatteryCurrent(double& current) override;
    dinrail::Status getBatteryCharge(double& charge) override;
    dinrail::Status getBatteryStatus(dinrail::BatteryStatus& status) override;
    dinrail::Status getBatteryTemperature(double& temperature) override;
    dinrail::Status getBatteryInfo(std::string& batteryInfo) override;
    dinrail::Status getBatteryCellsVoltage(dinrail::VectorProxy<double>::Ref cellVoltages) override;
    dinrail::Status
    getBatteryLatestEvents(dinrail::VectorProxy<dinrail::BatteryEvent>::Ref events) override;

private:
    // Must be called with m_mutex locked.
    dinrail::Status checkDataFreshness() const;
    dinrail::Status checkEventsFreshness() const;

    bool m_opened{false};
    double m_timeout{1.0};

    yarp::os::BufferedPort<yarp::os::Bottle> m_dataPort;
    yarp::os::BufferedPort<dinrail::BatteryYARPEvents> m_eventsPort;
    yarp::os::Port m_rpcPort;

    std::mutex m_rpcMutex;
    dinrail::BatteryYARPRPC m_rpc;

    mutable std::mutex m_mutex;
    bool m_dataReceived{false};
    double m_lastDataTime{0.0};
    double m_voltage{0.0};
    double m_current{0.0};
    double m_charge{0.0};
    double m_temperature{0.0};
    std::vector<double> m_cellsVoltage;

    bool m_eventsReceived{false};
    double m_lastEventsTime{0.0};
    std::int32_t m_eventsStatusCode{0};
    std::vector<dinrail::BatteryEvent> m_events;
};

#endif // DINRAIL_DRBATTERYNWCYARP_H
