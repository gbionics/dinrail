// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "DinRail2DProfileSensorNWCYarp.h"
#include "DinRail2DProfileSensorNWSYarp.h"

#include <dinrail/I2DProfileSensor.h>
#include <dinrail/I2DProfileSensorControl.h>
#include <dinrail/Yarp2DProfileSensorAdapters.h>

#include <yarp/dev/Drivers.h>
#include <yarp/dev/PolyDriver.h>
#include <yarp/dev/WrapperSingle.h>
#include <yarp/os/Network.h>
#include <yarp/os/Property.h>
#include <yarp/os/Time.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <mutex>
#include <vector>

namespace
{

using dinrail::ProfileSensorAcquisitionState;

class FakeProfileSensor : public yarp::dev::DeviceDriver, public dinrail::I2DProfileSensor
{
public:
    bool open(yarp::os::Searchable&) override
    {
        return true;
    }
    bool close() override
    {
        return true;
    }

    dinrail::Status getProfileSensorStatus(dinrail::ProfileSensorStatus& status) override
    {
        status = dinrail::ProfileSensorStatus::Ok;
        return dinrail::OkStatus();
    }
    dinrail::Status getProfileSensorFrameName(std::string& frameName) override
    {
        frameName = "profilometer_frame";
        return dinrail::OkStatus();
    }
    dinrail::Status getProfileSize(std::size_t& size) override
    {
        size = 3;
        return dinrail::OkStatus();
    }
    dinrail::Status
    getProfileMeasurementRange(dinrail::ProfileSensorMeasurementRange& range) override
    {
        range = {-0.1, 0.1, 0.05, 0.3};
        return dinrail::OkStatus();
    }
    dinrail::Status getProfile(dinrail::VectorProxy<double>::Ref x,
                               dinrail::VectorProxy<double>::Ref z,
                               dinrail::VectorProxy<double>::Ref intensity,
                               dinrail::Stamp& stamp) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (!profileStatus.ok())
        {
            return profileStatus;
        }
        const std::vector<double> xs{-0.05, 0.0, 0.05};
        const std::vector<double> zs{0.1, std::numeric_limits<double>::quiet_NaN(), 0.2};
        const std::vector<double> intensities{0.0, 500.0, 1200.0};
        if (!x.resizeVector(3) || !z.resizeVector(3)
            || !intensity.resizeVector(malformedIntensity ? 2 : 3))
        {
            return dinrail::Status(dinrail::StatusCode::InvalidArgument);
        }
        std::copy(xs.begin(), xs.end(), x.begin());
        std::copy(zs.begin(), zs.end(), z.begin());
        std::copy_n(intensities.begin(), intensity.size(), intensity.begin());
        stamp.time = std::chrono::nanoseconds(1234567890123);
        stamp.sequenceNumber = 42;
        return dinrail::OkStatus();
    }

    std::mutex mutex;
    dinrail::Status profileStatus;
    bool malformedIntensity{false};
};

class ControllableProfileSensor : public FakeProfileSensor,
                                  public dinrail::I2DProfileSensorControl
{
public:
    dinrail::Status startAcquisition() override
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (controlStatus.ok())
        {
            acquisitionState = ProfileSensorAcquisitionState::Acquiring;
        }
        return controlStatus;
    }
    dinrail::Status stopAcquisition() override
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (controlStatus.ok())
        {
            acquisitionState = ProfileSensorAcquisitionState::Stopped;
        }
        return controlStatus;
    }
    dinrail::Status getAcquisitionState(ProfileSensorAcquisitionState& state) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (controlStatus.ok())
        {
            state = acquisitionState;
        }
        return controlStatus;
    }

    ProfileSensorAcquisitionState acquisitionState{ProfileSensorAcquisitionState::Stopped};
    dinrail::Status controlStatus;
};

template <class Predicate> bool waitFor(Predicate&& predicate, double timeout = 5.0)
{
    const double start = yarp::os::Time::now();
    while (yarp::os::Time::now() - start < timeout)
    {
        if (predicate())
        {
            return true;
        }
        yarp::os::Time::delay(0.01);
    }
    return false;
}

} // namespace

TEST_CASE("dev::DinRail2DProfileSensorNWCYarpTest", "[yarp::dev]")
{
    const bool supportsControl = GENERATE(false, true);
    yarp::os::Network yarpNetwork;
    yarp::os::Network::setLocalMode(true);
    yarp::dev::Drivers::factory().add(
        new yarp::dev::DriverCreatorOf<FakeProfileSensor>("test_fake_profile_sensor", "", ""));
    yarp::dev::Drivers::factory().add(
        new yarp::dev::DriverCreatorOf<ControllableProfileSensor>(
            "test_controllable_profile_sensor", "", ""));
    yarp::dev::Drivers::factory().add(
        new yarp::dev::DriverCreatorOf<DinRail2DProfileSensorNWSYarp>("test_dr_2d_profile_sensor_"
                                                                      "nws_yarp",
                                                                      "",
                                                                      ""));
    yarp::dev::Drivers::factory().add(
        new yarp::dev::DriverCreatorOf<DinRail2DProfileSensorNWCYarp>("test_dr_2d_profile_sensor_"
                                                                      "nwc_yarp",
                                                                      "",
                                                                      ""));

    yarp::dev::PolyDriver fakeDriver;
    yarp::os::Property fakeConfig;
    fakeConfig.put("device",
                   supportsControl ? "test_controllable_profile_sensor" : "test_fake_profile_sensor");
    REQUIRE(fakeDriver.open(fakeConfig));
    FakeProfileSensor* fake = nullptr;
    REQUIRE(fakeDriver.view(fake));

    yarp::dev::PolyDriver nwsDriver;
    yarp::os::Property nwsConfig;
    nwsConfig.put("device", "test_dr_2d_profile_sensor_nws_yarp");
    nwsConfig.put("name", "/profile");
    nwsConfig.put("period", 0.01);
    REQUIRE(nwsDriver.open(nwsConfig));
    yarp::dev::WrapperSingle* wrapper = nullptr;
    REQUIRE(nwsDriver.view(wrapper));
    REQUIRE(wrapper->attach(&fakeDriver));

    yarp::dev::PolyDriver nwcDriver;
    yarp::os::Property nwcConfig;
    nwcConfig.put("device", "test_dr_2d_profile_sensor_nwc_yarp");
    nwcConfig.put("remote", "/profile");
    nwcConfig.put("local", "/profile_client");
    nwcConfig.put("timeout", 1.0);
    REQUIRE(nwcDriver.open(nwcConfig));
    dinrail::I2DProfileSensor* sensor = nullptr;
    REQUIRE(nwcDriver.view(sensor));
    REQUIRE(sensor != nullptr);

    dinrail::I2DProfileSensorControl* control = nullptr;
    REQUIRE(nwcDriver.view(control));
    auto state = ProfileSensorAcquisitionState::Acquiring;
    if (supportsControl)
    {
        REQUIRE(control->getAcquisitionState(state).ok());
        CHECK(state == ProfileSensorAcquisitionState::Stopped);
        REQUIRE(control->startAcquisition().ok());
        REQUIRE(control->startAcquisition().ok());
        REQUIRE(control->getAcquisitionState(state).ok());
        CHECK(state == ProfileSensorAcquisitionState::Acquiring);
        REQUIRE(control->stopAcquisition().ok());
        REQUIRE(control->stopAcquisition().ok());
        REQUIRE(control->getAcquisitionState(state).ok());
        CHECK(state == ProfileSensorAcquisitionState::Stopped);

        ControllableProfileSensor* controlled = nullptr;
        REQUIRE(fakeDriver.view(controlled));
        {
            std::lock_guard<std::mutex> lock(controlled->mutex);
            controlled->controlStatus = dinrail::Status(dinrail::StatusCode::Unavailable);
        }
        CHECK(control->startAcquisition().code() == dinrail::StatusCode::Unavailable);
        CHECK(control->stopAcquisition().code() == dinrail::StatusCode::Unavailable);
        state = ProfileSensorAcquisitionState::Acquiring;
        CHECK(control->getAcquisitionState(state).code() == dinrail::StatusCode::Unavailable);
        CHECK(state == ProfileSensorAcquisitionState::Acquiring);
    } else
    {
        CHECK(control->startAcquisition().code() == dinrail::StatusCode::Unimplemented);
        CHECK(control->stopAcquisition().code() == dinrail::StatusCode::Unimplemented);
        CHECK(control->getAcquisitionState(state).code() == dinrail::StatusCode::Unimplemented);
        CHECK(state == ProfileSensorAcquisitionState::Acquiring);
    }

    std::string frameName;
    REQUIRE(sensor->getProfileSensorFrameName(frameName).ok());
    CHECK(frameName == "profilometer_frame");

    std::size_t size = 0;
    REQUIRE(sensor->getProfileSize(size).ok());
    CHECK(size == 3);

    dinrail::ProfileSensorMeasurementRange range;
    REQUIRE(sensor->getProfileMeasurementRange(range).ok());
    CHECK(range.xMin == -0.1);
    CHECK(range.xMax == 0.1);
    CHECK(range.zMin == 0.05);
    CHECK(range.zMax == 0.3);

    std::vector<double> x;
    std::vector<double> z;
    std::vector<double> intensity;
    dinrail::Stamp stamp;
    REQUIRE(waitFor([&] { return sensor->getProfile(x, z, intensity, stamp).ok(); }));
    REQUIRE(x.size() == 3);
    REQUIRE(z.size() == 3);
    CHECK(x[0] == -0.05);
    CHECK(x[2] == 0.05);
    CHECK(z[0] == 0.1);
    CHECK(std::isnan(z[1]));
    CHECK(z[2] == 0.2);
    CHECK(intensity == std::vector<double>{0.0, 500.0, 1200.0});
    CHECK(stamp.time == std::chrono::nanoseconds(1234567890123));
    CHECK(stamp.sequenceNumber == 42);

    dinrail::ProfileSensorStatus sensorStatus = dinrail::ProfileSensorStatus::Unknown;
    REQUIRE(sensor->getProfileSensorStatus(sensorStatus).ok());
    CHECK(sensorStatus == dinrail::ProfileSensorStatus::Ok);

    {
        std::lock_guard<std::mutex> lock(fake->mutex);
        fake->malformedIntensity = true;
    }
    CHECK(waitFor([&] {
        return sensor->getProfile(x, z, intensity, stamp).code() == dinrail::StatusCode::DataLoss;
    }));

    // Errors returned by the wrapped device are forwarded to the client
    {
        std::lock_guard<std::mutex> lock(fake->mutex);
        fake->profileStatus = dinrail::Status(dinrail::StatusCode::Unavailable);
    }
    CHECK(waitFor([&] {
        return sensor->getProfile(x, z, intensity, stamp).code() == dinrail::StatusCode::Unavailable;
    }));

    // Once the server stops streaming, the client reports a timeout
    REQUIRE(wrapper->detach());
    CHECK(waitFor([&] {
        return sensor->getProfileSensorStatus(sensorStatus).ok()
               && sensorStatus == dinrail::ProfileSensorStatus::Timeout;
    }));
    CHECK(sensor->getProfile(x, z, intensity, stamp).code() == dinrail::StatusCode::DeadlineExceeded);

    // Without an attached device, the RPC calls fail
    CHECK(sensor->getProfileSize(size).code() == dinrail::StatusCode::FailedPrecondition);
    CHECK(control->startAcquisition().code() == dinrail::StatusCode::FailedPrecondition);
    CHECK(control->stopAcquisition().code() == dinrail::StatusCode::FailedPrecondition);
    CHECK(control->getAcquisitionState(state).code() == dinrail::StatusCode::FailedPrecondition);

    CHECK(nwcDriver.close());
    CHECK(nwsDriver.close());
    CHECK(fakeDriver.close());
}

TEST_CASE("Profile client rejects misaligned intensities and undersized fixed outputs", "[yarp::dev]")
{
    yarp::os::Network yarpNetwork;
    DinRail2DProfileSensorNWCYarp client;
    dinrail::ProfileSensor2DYARPData data;
    data.profile_status_code = static_cast<std::int32_t>(dinrail::StatusCode::Ok);
    data.x = {0.1, 0.2};
    data.z = {0.3, 0.4};
    data.intensity = {100.0};
    client.onRead(data);
    std::vector<double> x, z, intensity;
    dinrail::Stamp stamp;
    CHECK(client.getProfile(x, z, intensity, stamp).code() == dinrail::StatusCode::DataLoss);

    data.intensity = {100.0, std::numeric_limits<double>::quiet_NaN()};
    client.onRead(data);
    std::array<double, 1> undersizedIntensity{};
    CHECK(client.getProfile(x, z, undersizedIntensity, stamp).code()
          == dinrail::StatusCode::InvalidArgument);
    std::array<double, 2> fixedIntensity{};
    REQUIRE(client.getProfile(x, z, fixedIntensity, stamp).ok());
    CHECK(fixedIntensity[0] == 100.0);
    CHECK(std::isnan(fixedIntensity[1]));
}

TEST_CASE("Profile identity adapters forward intensity and acquisition control", "[yarp::dev]")
{
    ControllableProfileSensor source;
    dinrail::InterfaceAdapter<dinrail::I2DProfileSensor, dinrail::I2DProfileSensor> sensor;
    sensor.bind(source);
    std::vector<double> x, z, intensity;
    dinrail::Stamp stamp;
    REQUIRE(sensor.getProfile(x, z, intensity, stamp).ok());
    CHECK(intensity == std::vector<double>{0.0, 500.0, 1200.0});

    dinrail::InterfaceAdapter<dinrail::I2DProfileSensorControl, dinrail::I2DProfileSensorControl>
        control;
    control.bind(source);
    auto state = ProfileSensorAcquisitionState::Stopped;
    REQUIRE(control.startAcquisition().ok());
    REQUIRE(control.getAcquisitionState(state).ok());
    CHECK(state == ProfileSensorAcquisitionState::Acquiring);
    REQUIRE(control.stopAcquisition().ok());
    REQUIRE(control.getAcquisitionState(state).ok());
    CHECK(state == ProfileSensorAcquisitionState::Stopped);
}
