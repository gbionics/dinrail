// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <dinrail/IPreciselyTimed.h>

TEST_CASE("Stamp conversion to and from seconds", "[PreciselyTimed]")
{
    using namespace std::chrono_literals;

    const dinrail::Stamp stamp{1500ms, 7};
    REQUIRE_THAT(dinrail::toSeconds(stamp), Catch::Matchers::WithinAbs(1.5, 1e-12));

    const dinrail::Stamp converted = dinrail::stampFromSeconds(1.5, 7);
    REQUIRE(converted.time == 1500ms);
    REQUIRE(converted.sequenceNumber == 7);

    // Time is rounded to the nearest nanosecond, also for negative values
    REQUIRE(dinrail::stampFromSeconds(2.0000000004).time == 2000000000ns);
    REQUIRE(dinrail::stampFromSeconds(-2.0000000006).time == -2000000001ns);
    REQUIRE(dinrail::stampFromSeconds(0.0).sequenceNumber == 0);
}
