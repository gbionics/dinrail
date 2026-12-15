// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include <catch2/catch_test_macros.hpp>

#include <dinrail/ISignalProducers.h>

#include <future>

TEST_CASE("getDefaultProducerName returns a stable non-empty name", "[SignalProducers]")
{
    const std::optional<std::string> name = dinrail::getDefaultProducerName();
    REQUIRE(name.has_value());
    REQUIRE_FALSE(name->empty());
    REQUIRE(dinrail::getDefaultProducerName() == name);

    // The name is the same regardless of the calling thread
    REQUIRE(std::async(std::launch::async, [] { return dinrail::getDefaultProducerName(); }).get()
            == name);
}
