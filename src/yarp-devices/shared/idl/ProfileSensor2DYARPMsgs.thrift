/*
 * SPDX-FileCopyrightText: Generative Bionics S.R.L.
 * SPDX-License-Identifier: BSD-3-Clause
 */

namespace yarp dinrail

const i16 protocol_version = 1;

/**
 * Profile streamed by dr_2d_profile_sensor_nws_yarp on its <name>/data:o port.
 */
struct ProfileSensor2DYARPData
{
  /** dinrail::StatusCode returned by I2DProfileSensor::getProfile. */
  1: i32 profile_status_code = 14;
  /** dinrail::ProfileSensorStatus of the sensor, Unknown (5) by default. */
  2: i32 sensor_status = 5;
  3: list<double> x;
  4: list<double> z;
  /** Timestamp of the profile, in nanoseconds. */
  5: i64 timestamp_ns;
  6: i32 sequence_number;
  /** Raw per-point intensity on the device-dependent scale, same size as x and z. */
  7: list<double> intensity;
}

struct ProfileSensor2DYARPFrameName
{
  /** dinrail::StatusCode of the operation, Unavailable (14) by default to detect transport failures. */
  1: i32 status_code = 14;
  2: string frame_name;
}

struct ProfileSensor2DYARPSize
{
  /** dinrail::StatusCode of the operation, Unavailable (14) by default to detect transport failures. */
  1: i32 status_code = 14;
  2: i64 size;
}

struct ProfileSensor2DYARPMeasurementRange
{
  /** dinrail::StatusCode of the operation, Unavailable (14) by default to detect transport failures. */
  1: i32 status_code = 14;
  2: double x_min;
  3: double x_max;
  4: double z_min;
  5: double z_max;
}

struct ProfileSensor2DYARPStatus
{
  /** dinrail::StatusCode of the operation, Unavailable (14) by default to detect transport failures. */
  1: i32 status_code = 14;
}

struct ProfileSensor2DYARPAcquisitionState
{
  /** dinrail::StatusCode of the operation, Unavailable (14) by default to detect transport failures. */
  1: i32 status_code = 14;
  2: bool acquiring;
}

/**
 * RPC service exposed by dr_2d_profile_sensor_nws_yarp on its <name>/rpc:i port.
 */
service ProfileSensor2DYARPRPC
{
  ProfileSensor2DYARPFrameName getProfileSensorFrameNameRPC();
  ProfileSensor2DYARPSize getProfileSizeRPC();
  ProfileSensor2DYARPMeasurementRange getProfileMeasurementRangeRPC();
  ProfileSensor2DYARPStatus startAcquisitionRPC();
  ProfileSensor2DYARPStatus stopAcquisitionRPC();
  ProfileSensor2DYARPAcquisitionState getAcquisitionStateRPC();
}
