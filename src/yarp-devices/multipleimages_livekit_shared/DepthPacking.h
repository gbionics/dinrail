// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#ifndef DINRAIL_DEPTH_PACKING_H
#define DINRAIL_DEPTH_PACKING_H

#include <opencv2/core/mat.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace dinrail::multipleimages_livekit
{

/**
 * @brief Parameters of the packing of a DEPTH16 image (millimetres) in a video frame.
 */
struct DepthPackingParams
{
    /**
     * Distance in millimetres at which the quantization step of the depth doubles. Below it the
     * step is almost constant, and beyond it grows with the square of the distance, as the noise of
     * the stereo and structured light sensors does.
     */
    double rangeMm{5000.0};
    /** Quantization step in millimetres close to the sensor. */
    double stepMm{2.0};

    bool operator==(const DepthPackingParams&) const = default;
};

/**
 * @brief Pack a depth image in the planes of a video frame (I420), and unpack it, so that it can be
 * streamed with a lossy video codec.
 *
 * The depth is quantized with a step that grows with the distance, to a code between 1 and
 * `maxCode()`, and 0 is for the pixels without measurement. Video codecs have 8 bits per sample and
 * the chroma planes have a quarter of the pixels, and they add noise, so the code is split in two
 * parts that are robust to it:
 *
 * - the luma plane has a coarse version of the code, for each pixel, with a spacing between the
 *   levels that is larger than the noise of the codec;
 * - the two chroma planes have the sine and the cosine of the fine position of the code in a period
 *   of `period()` codes (a quarter of the codes), for each block of 2x2 pixels. The phase is much
 * more precise than the value of a sample, as the noise changes the amplitude and the phase little.
 *
 * The decoder uses the luma to find the period of each pixel, and the chroma for the position in
 * it. Where the chroma is not reliable (for example in a depth edge, where the pixels of a block
 * are far from each other) it only uses the luma, so the error there is the one of the coarse
 * version.
 */
class DepthPacking
{
public:
    /**
     * @param threads Maximum number of threads used by pack() and unpack(): 0 lets OpenCV choose
     * (usually all the cores), 1 runs them in the calling thread.
     */
    explicit DepthPacking(const DepthPackingParams& params = {}, int threads = 0);

    const DepthPackingParams& params() const;

    // The codes of a period of the fine position, that is a quarter of the codes: it must be larger
    // than twice the error of the coarse version, that depends on the noise of the codec
    int period() const;

    /** Largest code, that is the one of a depth of 65.535 m. */
    int maxCode() const;

    /** Code of a depth in millimetres, 0 only for 0. */
    int encode(std::uint16_t depth) const;

    /** Depth in millimetres of a code, that can be fractional. */
    double decode(double code) const;

    /**
     * @brief Fill the planes of an I420 frame, with the given size, from a CV_16UC1 depth image.
     * @param y Luma, as many rows and columns as the image, continuous.
     * @param u Chroma, `(rows + 1) / 2` rows and `(cols + 1) / 2` columns, continuous.
     * @param v As `u`.
     */
    void pack(const cv::Mat& depth, cv::Mat& y, cv::Mat& u, cv::Mat& v) const;

    /**
     * @brief Depth image (CV_16UC1) from the planes of an I420 frame.
     * @param y The planes, with the layout filled by pack(), or the one of a received frame.
     */
    void unpack(const cv::Mat& y, const cv::Mat& u, const cv::Mat& v, cv::Mat& depth) const;

private:
    DepthPackingParams m_params;
    int m_maxCode{0};
    int m_period{0};
    int m_threads{0};
    std::vector<std::uint16_t> m_encodeTable;
    // Depth of each code, with one more to interpolate
    std::vector<float> m_decodeTable;
    // Chroma (u, v) of each position in the period, and the position of each pair of chroma values
    std::vector<std::array<std::uint8_t, 2>> m_chromaTable;
    std::vector<float> m_phaseTable;
};

} // namespace dinrail::multipleimages_livekit

#endif // DINRAIL_DEPTH_PACKING_H
