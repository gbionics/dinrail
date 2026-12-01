// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_I2DPROFILOMETER2D_H
#define DINRAIL_I2DPROFILOMETER2D_H

#include <dinrail/IPreciselyTimed.h>
#include <dinrail/Status.h>
#include <dinrail/VectorProxy.h>

#include <cstddef>
#include <string>

namespace dinrail
{

/**
 * @brief Operating status of a 2D profile sensor.
 *
 * The numeric values intentionally match `dinrail::MAS_status`.
 */
enum class Profilometer2DStatus : int
{
    /** The sensor is working correctly. */
    Ok = 0,
    /** The sensor is in a generic error state. */
    Error = 1,
    /** The sensor measurement overflowed. */
    Overflow = 2,
    /** The latest measurement is too old. */
    Timeout = 3,
    /** No measurement has been received yet. */
    WaitingForFirstRead = 4,
    /** The sensor state cannot be determined. */
    Unknown = 5,
};

/**
 * @brief Trapezoidal bounds of profile coordinates that the sensor can measure, in metres.
 *
 * The bounds use the same frame as the coordinates returned by getProfile(). `x` is
 * along the projected laser line and `z` is along the measurement axis. The two x
 * bounds at each z plane define the four vertices of the measurable trapezoid; its
 * lateral boundaries are assumed to vary linearly between zMin and zMax.
 */
struct Profilometer2DMeasurementRange
{
     /** Smallest measurable z coordinate, in metres. */
    double zMin{0.0};
    double zMax{0.0};
     /** Smallest measurable x coordinate at zMin, in metres. */
     double xMinAtZMin{0.0};
     /** Largest measurable x coordinate at zMin, in metres. */
     double xMaxAtZMin{0.0};
     /** Smallest measurable x coordinate at zMax, in metres. */
     double xMinAtZMax{0.0};
     /** Largest measurable x coordinate at zMax, in metres. */
     double xMaxAtZMax{0.0};
};

/**
 * @brief Read-only interface for 2D profile sensors (profilometers, laser line scanners).
 *
 * A profile is a sequence of points lying in the measurement plane of the sensor.
 * Each point `i` is described by the pair `(x[i], z[i])`, expressed in metres in the
 * frame returned by getProfilometer2DFrameName(), where:
 * - `x` is the coordinate along the projected laser line;
 * - `z` is the coordinate along the measurement (depth) axis of the sensor.
 * Each point also has a raw intensity value, with a device-dependent scale.
 * Intensity values are not normalized; an unavailable intensity is reported as NaN.
 *
 * Points that could not be measured (for example out of range or occluded points)
 * are reported as NaN in both coordinates.
 */
class IProfilometer2D
{
public:
    /**
     * @brief Virtual destructor.
     */
    virtual ~IProfilometer2D();

    /**
     * @brief Get the operating status of the sensor.
     * @param status Output variable receiving the sensor status.
     * @return The outcome of the operation.
     */
    virtual Status getProfilometer2DStatus(Profilometer2DStatus& status) = 0;

    /**
     * @brief Get the name of the frame in which the profile points are expressed.
     * @param frameName Output string receiving the frame name.
     * @return The outcome of the operation.
     */
    virtual Status getProfilometer2DFrameName(std::string& frameName) = 0;

    /**
     * @brief Get the number of points in the latest profile.
     *
     * The size may vary between profiles. The vectors returned by getProfile()
     * determine the size of that particular acquisition.
     * @param size Output variable receiving the number of points.
     * @return The outcome of the operation.
     */
    virtual Status getProfileSize(std::size_t& size) = 0;

    /**
    * @brief Get the trapezoidal coordinate-space bounds of the sensor's measurable profile.
    *
    * The bounds are in metres and in the same frame as the coordinates returned by
    * getProfile(). The x bounds are reported at both z planes, allowing the field of
    * view to widen or narrow with distance.
     * @param range Output variable receiving the measurement range, in metres.
     * @return The outcome of the operation.
     */
    virtual Status getProfileMeasurementRange(Profilometer2DMeasurementRange& range) = 0;

    /**
     * @brief Get the last measured profile.
     *
     * The output vectors are resized to the profile size if they are resizable,
     * otherwise their size must already match the profile size.
     *
     * @param x Output vector receiving the x coordinate of each point, in metres.
     * @param z Output vector receiving the z coordinate of each point, in metres.
     * @param intensity Output vector receiving one raw intensity per point, on the
     * device-dependent scale. Has the same size and point ordering as @p x and @p z.
     * @param stamp Output variable receiving the timestamp of the profile.
     * @return The outcome of the operation.
     */
    virtual Status getProfile(VectorProxy<double>::Ref x,
                              VectorProxy<double>::Ref z,
                              VectorProxy<double>::Ref intensity,
                              Stamp& stamp) = 0;
};

} // namespace dinrail

#endif // DINRAIL_I2DPROFILOMETER2D_H
