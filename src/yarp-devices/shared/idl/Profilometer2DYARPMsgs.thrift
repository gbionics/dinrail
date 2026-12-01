/*
 * SPDX-FileCopyrightText: Generative Bionics S.R.L.
 * SPDX-License-Identifier: BSD-3-Clause
 */

namespace yarp dinrail

const i16 protocol_version = 1;

/**
 * Profile streamed by dr_profilometer2d_nws_yarp on its <name>/data:o port.
 */
struct Profilometer2DYARPData
{
  /** Timestamp of the profile, in nanoseconds. */
  1: i64 timestamp_ns;
  2: i32 sequence_number;
  /** dinrail::StatusCode returned by IProfilometer2D::getProfile. */
  3: i32 profile_status_code = 14;
  /** dinrail::Profilometer2DStatus of the sensor, Unknown (5) by default. */
  4: i32 sensor_status = 5;
  5: list<double> x;
  6: list<double> z;
  /** Raw per-point intensity on the device-dependent scale, same size as x and z. */
  7: list<double> intensity;
}

struct Profilometer2DYARPFrameName
{
  /** dinrail::StatusCode of the operation, Unavailable (14) by default to detect transport failures. */
  1: i32 status_code = 14;
  2: string frame_name;
}

struct Profilometer2DYARPSize
{
  /** dinrail::StatusCode of the operation, Unavailable (14) by default to detect transport failures. */
  1: i32 status_code = 14;
  2: i64 size;
}

struct Profilometer2DYARPMeasurementRange
{
  /** dinrail::StatusCode of the operation, Unavailable (14) by default to detect transport failures. */
  1: i32 status_code = 14;
  2: double z_min;
  3: double z_max;
  4: double x_min_at_z_min;
  5: double x_max_at_z_min;
  6: double x_min_at_z_max;
  7: double x_max_at_z_max;
}

struct Profilometer2DYARPStatus
{
  /** dinrail::StatusCode of the operation, Unavailable (14) by default to detect transport failures. */
  1: i32 status_code = 14;
}

struct Profilometer2DYARPAcquisitionState
{
  /** dinrail::StatusCode of the operation, Unavailable (14) by default to detect transport failures. */
  1: i32 status_code = 14;
  2: bool acquiring;
}

/**
 * RPC service exposed by dr_profilometer2d_nws_yarp on its <name>/rpc:i port.
 */
service Profilometer2DYARPRPC
{
  Profilometer2DYARPFrameName getProfilometer2DFrameNameRPC();
  Profilometer2DYARPSize getProfileSizeRPC();
  Profilometer2DYARPMeasurementRange getProfileMeasurementRangeRPC();
  Profilometer2DYARPStatus startAcquisitionRPC();
  Profilometer2DYARPStatus stopAcquisitionRPC();
  Profilometer2DYARPAcquisitionState getAcquisitionStateRPC();
}
