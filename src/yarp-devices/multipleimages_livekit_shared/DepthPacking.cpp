// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include "DepthPacking.h"

#include <opencv2/core/utility.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace dinrail::multipleimages_livekit
{

namespace
{

// Luma of the pixels without measurement, and the lowest value that is still one of them. The
// codes use the rest of the range, as the codecs work with limited ranges.
constexpr int kInvalidLuma = 16;
constexpr int kInvalidThreshold = 28;
constexpr int kLumaMin = 40;
constexpr int kLumaMax = 235;
constexpr int kLumaLevels = kLumaMax - kLumaMin;
// Chroma: the center of the range and the radius of the circle where the phase is drawn
constexpr int kChromaCenter = 128;
constexpr double kChromaAmplitude = 100.0;
// If the circle is smaller than this the chroma is not reliable, as in a depth edge
constexpr double kMinReliableAmplitude = 40.0;
// If the position from the chroma is further than this fraction of the period from the coarse
// code, it is wrong
constexpr double kMaxCoarseGapFraction = 0.3;
constexpr double kTwoPi = 2.0 * std::numbers::pi;
// Resolution of the position of the code in the period that is used to compute the chroma
constexpr int kPhaseSteps = 12;

// The rows are split in at most `threads` tasks, or as OpenCV decides if it is 0
void runParallel(const cv::Range& range,
                 int threads,
                 const std::function<void(const cv::Range&)>& body)
{
    if (threads == 1)
    {
        body(range);
        return;
    }
    cv::parallel_for_(range, body, threads > 0 ? threads : -1.0);
}

} // namespace

DepthPacking::DepthPacking(const DepthPackingParams& params, int threads)
    : m_params(params)
    , m_threads(threads)
{
    if (threads < 0)
    {
        throw std::invalid_argument("The number of threads of the depth packing cannot be "
                                    "negative");
    }
    if (!std::isfinite(params.rangeMm) || params.rangeMm <= 0.0 || !std::isfinite(params.stepMm)
        || params.stepMm <= 0.0)
    {
        throw std::invalid_argument("The range and the step of the depth packing must be "
                                    "finite and positive");
    }
    constexpr int kMaxDepth = std::numeric_limits<std::uint16_t>::max();
    const double maxAngle = std::atan2(kMaxDepth, params.rangeMm);
    const double scale = params.rangeMm / params.stepMm;
    const double maxCode = std::round(scale * maxAngle);
    if (!(maxCode <= kMaxDepth))
    {
        throw std::invalid_argument("The step of the depth packing is too small for its range");
    }
    if (maxCode < 256)
    {
        throw std::invalid_argument("The step of the depth packing is too large for its range");
    }
    m_maxCode = static_cast<int>(maxCode);
    m_period = m_maxCode / 4;

    m_encodeTable.resize(kMaxDepth + 1);
    m_encodeTable[0] = 0;
    for (int depth = 1; depth <= kMaxDepth; ++depth)
    {
        const long code = std::lround(scale * std::atan2(depth, params.rangeMm));
        m_encodeTable[depth] = static_cast<std::uint16_t>(std::clamp<long>(code, 1, m_maxCode));
    }

    m_decodeTable.resize(static_cast<std::size_t>(m_maxCode) + 2);
    for (std::size_t code = 0; code < m_decodeTable.size(); ++code)
    {
        const double angle = static_cast<double>(code) / scale;
        m_decodeTable[code] = angle >= maxAngle
                                  ? static_cast<float>(kMaxDepth)
                                  : static_cast<float>(std::min(params.rangeMm * std::tan(angle),
                                                                static_cast<double>(kMaxDepth)));
    }
    m_decodeTable[0] = 0.0F;

    // The chroma of a position in the period, in steps of 1 / kPhaseSteps codes
    const int phaseCount = m_period * kPhaseSteps;
    m_chromaTable.resize(static_cast<std::size_t>(phaseCount));
    for (int i = 0; i < phaseCount; ++i)
    {
        const double phase = kTwoPi * i / phaseCount;
        m_chromaTable[i] = {static_cast<std::uint8_t>(
                                std::lround(kChromaCenter + kChromaAmplitude * std::sin(phase))),
                            static_cast<std::uint8_t>(
                                std::lround(kChromaCenter + kChromaAmplitude * std::cos(phase)))};
    }

    // The position in the period of each pair of chroma values, negative if it is not reliable
    m_phaseTable.resize(256 * 256);
    for (int u = 0; u < 256; ++u)
    {
        for (int v = 0; v < 256; ++v)
        {
            const double sine = u - kChromaCenter;
            const double cosine = v - kChromaCenter;
            float position = -1.0F;
            if (std::hypot(sine, cosine) >= kMinReliableAmplitude)
            {
                double phase = std::atan2(sine, cosine);
                if (phase < 0.0)
                {
                    phase += kTwoPi;
                }
                position = static_cast<float>(phase / kTwoPi * m_period);
            }
            m_phaseTable[static_cast<std::size_t>(u) * 256 + v] = position;
        }
    }
}

const DepthPackingParams& DepthPacking::params() const
{
    return m_params;
}

int DepthPacking::maxCode() const
{
    return m_maxCode;
}

int DepthPacking::period() const
{
    return m_period;
}

int DepthPacking::encode(std::uint16_t depth) const
{
    return m_encodeTable[depth];
}

double DepthPacking::decode(double code) const
{
    if (!(code > 0.0))
    {
        return 0.0;
    }
    code = std::min(code, static_cast<double>(m_maxCode));
    const auto low = static_cast<std::size_t>(code);
    const double fraction = code - static_cast<double>(low);
    return m_decodeTable[low] * (1.0 - fraction) + m_decodeTable[low + 1] * fraction;
}

void DepthPacking::pack(const cv::Mat& depth, cv::Mat& y, cv::Mat& u, cv::Mat& v) const
{
    if (depth.type() != CV_16UC1 || depth.empty())
    {
        throw std::invalid_argument("Only a non-empty CV_16UC1 depth image can be packed");
    }
    const int rows = depth.rows;
    const int cols = depth.cols;
    const int chromaRows = (rows + 1) / 2;
    const int chromaCols = (cols + 1) / 2;
    y.create(rows, cols, CV_8UC1);
    u.create(chromaRows, chromaCols, CV_8UC1);
    v.create(chromaRows, chromaCols, CV_8UC1);

    // Each task fills the luma and the chroma of its block rows
    runParallel(cv::Range(0, chromaRows), m_threads, [&](const cv::Range& blockRows) {
        const int phaseCount = m_period * kPhaseSteps;
        for (int blockRow = blockRows.start; blockRow < blockRows.end; ++blockRow)
        {
            const int firstRow = 2 * blockRow;
            const int lastRow = std::min(firstRow + 2, rows);
            for (int row = firstRow; row < lastRow; ++row)
            {
                const auto* in = depth.ptr<std::uint16_t>(row);
                auto* out = y.ptr<std::uint8_t>(row);
                for (int col = 0; col < cols; ++col)
                {
                    const int code = m_encodeTable[in[col]];
                    out[col] = code == 0 ? static_cast<std::uint8_t>(kInvalidLuma)
                                         : static_cast<std::uint8_t>(
                                               kLumaMin
                                               + (code * kLumaLevels + m_maxCode / 2) / m_maxCode);
                }
            }

            auto* uOut = u.ptr<std::uint8_t>(blockRow);
            auto* vOut = v.ptr<std::uint8_t>(blockRow);
            for (int blockCol = 0; blockCol < chromaCols; ++blockCol)
            {
                // Mean code of the pixels of the block with a measurement
                int sum = 0;
                int count = 0;
                for (int row = firstRow; row < lastRow; ++row)
                {
                    const auto* in = depth.ptr<std::uint16_t>(row);
                    for (int col = 2 * blockCol; col < std::min(2 * blockCol + 2, cols); ++col)
                    {
                        const int code = m_encodeTable[in[col]];
                        if (code != 0)
                        {
                            sum += code;
                            ++count;
                        }
                    }
                }
                if (count == 0)
                {
                    uOut[blockCol] = vOut[blockCol] = static_cast<std::uint8_t>(kChromaCenter);
                    continue;
                }
                // The count is at most 4, so the position is a multiple of 1 / 12 of a code
                const int position = (sum * (kPhaseSteps / count)) % phaseCount;
                const auto& chroma = m_chromaTable[static_cast<std::size_t>(position)];
                uOut[blockCol] = chroma[0];
                vOut[blockCol] = chroma[1];
            }
        }
    });
}

void DepthPacking::unpack(const cv::Mat& y, const cv::Mat& u, const cv::Mat& v, cv::Mat& depth) const
{
    const int rows = y.rows;
    const int cols = y.cols;
    if (y.type() != CV_8UC1 || u.type() != CV_8UC1 || v.type() != CV_8UC1 || y.empty()
        || u.rows != (rows + 1) / 2 || u.cols != (cols + 1) / 2 || v.size() != u.size())
    {
        throw std::invalid_argument("The planes to unpack do not have the layout of an I420 frame");
    }
    depth.create(rows, cols, CV_16UC1);

    runParallel(cv::Range(0, rows), m_threads, [&](const cv::Range& range) {
        const double maxCode = m_maxCode;
        for (int row = range.start; row < range.end; ++row)
        {
            const auto* in = y.ptr<std::uint8_t>(row);
            const auto* uIn = u.ptr<std::uint8_t>(row / 2);
            const auto* vIn = v.ptr<std::uint8_t>(row / 2);
            auto* out = depth.ptr<std::uint16_t>(row);
            for (int col = 0; col < cols; ++col)
            {
                if (in[col] < kInvalidThreshold)
                {
                    out[col] = 0;
                    continue;
                }
                double code
                    = std::max(1.0,
                               static_cast<double>(in[col] - kLumaMin) * m_maxCode / kLumaLevels);
                const double phase
                    = m_phaseTable[static_cast<std::size_t>(uIn[col / 2]) * 256 + vIn[col / 2]];
                if (phase >= 0.0)
                {
                    const double fine = std::round((code - phase) / m_period) * m_period + phase;
                    if (std::abs(fine - code) <= kMaxCoarseGapFraction * m_period)
                    {
                        code = fine;
                    }
                }
                out[col] = static_cast<std::uint16_t>(
                    std::lround(decode(std::clamp(code, 1.0, maxCode))));
            }
        }
    });
}

} // namespace dinrail::multipleimages_livekit
