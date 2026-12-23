#ifndef DINRAIL_DRBATTERYNWSYARP_H
#define DINRAIL_DRBATTERYNWSYARP_H

#include <dinrail/BatteryYARPEvents.h>
#include <dinrail/BatteryYARPRPC.h>
#include <dinrail/IBattery.h>

#include <yarp/dev/DeviceDriver.h>
#include <yarp/dev/WrapperSingle.h>
#include <yarp/os/Bottle.h>
#include <yarp/os/BufferedPort.h>
#include <yarp/os/PeriodicThread.h>
#include <yarp/os/Port.h>

#include <mutex>
#include <string>
#include <vector>

/**
 * @brief Battery server with a periodic Bottle stream at <name>/data:o.
 *
 * Parameters: name (absolute port prefix), period (seconds, default 0.02),
 * event_capacity (maximum events requested per sample, default 100).
 * data:o: [voltage, current, charge, temperature, [cell voltages]].
 * Charge is rounded to the nearest integer percentage; failed samples are skipped.
 * events:o: BatteryYARPEvents with status, timestamps, and uint32 codes encoded as int64.
 * rpc:i: BatteryYARPRPC with on-demand battery info and status operations.
 * The envelope contains the publication time, not the measurement time.
 */
class DrBatteryNwsYarp final : public yarp::dev::DeviceDriver,
                               public yarp::dev::WrapperSingle,
                               public yarp::os::PeriodicThread,
                               public dinrail::IBattery,
                               public dinrail::BatteryYARPRPC
{
public:
    DrBatteryNwsYarp();
    ~DrBatteryNwsYarp() override;

    bool open(yarp::os::Searchable& config) override;
    bool close() override;
    bool attach(yarp::dev::PolyDriver* device) override;
    bool detach() override;
    void run() override;

    dinrail::Status getBatteryVoltage(double& voltage) override;
    dinrail::Status getBatteryCurrent(double& current) override;
    dinrail::Status getBatteryCharge(double& charge) override;
    dinrail::Status getBatteryStatus(dinrail::BatteryStatus& status) override;
    dinrail::Status getBatteryTemperature(double& temperature) override;
    dinrail::Status getBatteryInfo(std::string& batteryInfo) override;
    dinrail::BatteryYARPInfo getBatteryInfo() override;
    dinrail::BatteryYARPStatus getBatteryStatus() override;
    dinrail::Status getBatteryCellsVoltage(dinrail::VectorProxy<double>::Ref cellVoltages) override;
    dinrail::Status
    getBatteryLatestEvents(dinrail::VectorProxy<dinrail::BatteryEvent>::Ref events) override;

private:
    std::mutex m_mutex;
    dinrail::IBattery* m_battery{nullptr};
    bool m_opened{false};
    std::size_t m_eventCapacity{100};
    yarp::os::BufferedPort<yarp::os::Bottle> m_dataPort;
    yarp::os::BufferedPort<dinrail::BatteryYARPEvents> m_eventsPort;
    yarp::os::Port m_rpcPort;
};

#endif
