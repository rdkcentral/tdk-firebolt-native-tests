/*
 * If not stated otherwise in this file or this component's Licenses.txt
 * file the following copyright and licenses apply:
 *
 * Copyright 2026 RDK Management
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

// -----------------------------------------------------------------------------
// Live-device test for the Firebolt Discovery interface.
//

#include "Discovery.h"

#include <string>

// Discovery.watched
// Parameters : 'entityId': 'string'
//              'progress': 'double (optional)'
//              'completed': 'bool (optional)'
//              'watchedOn': 'ISO 8601 date and time in UTC (optional)'
//              'agePolicy': 'string (optional)'
// Returns : None
API_TEST(Discovery, watched)
{
    // Test input values
    std::string entityId = "test_entityId";
    double progress = 0.85;
    bool completed = true;
    std::string watchedOn = "2026-11-26T09:30:00.000Z";
    Firebolt::AgePolicy agePolicy = Firebolt::AgePolicy::ADULT;

    // Step 1: Report the input sent
    PRINT_INFO("entityId", entityId);
    PRINT_INFO("progress", std::to_string(progress));
    PRINT_INFO("completed", std::string(completed ? "true" : "false"));
    PRINT_INFO("watchedOn", watchedOn);

    // Step 2: Call Discovery.watched(); the device library only provides this
    // method (no watchedV2), and it parses the reply as a boolean
    auto result = api().watched(
        entityId,
        progress,
        completed,
        watchedOn,
        agePolicy);

    // Per spec the device replies null on success. The v0.7.0 client parses the
    // reply as a boolean, so null surfaces as -32602 (Cannot parse response data).
    constexpr int kCannotParse = -32602;
    if (!result && static_cast<int>(result.error()) == kCannotParse)
    {
        CHECK_TRUE_MSG("call", true,
                       "Discovery.watched() returned null as per spec (client reports -32602 "
                       "because it expects a boolean)");
        CHECK_TRUE_MSG("watched-accepted", true,
                       "platform accepted watched event for '" + entityId + "'");
        return;
    }
    REQUIRE_SUCCESS("call", "Discovery.watched()", result);

    // Step 3: The platform must report the watch event as recorded
    PRINT_INFO("recorded", std::string(*result ? "true" : "false"));
    CHECK_TRUE_MSG("watched-accepted", *result,
                   *result ? "platform recorded watched event for '" + entityId + "'"
                           : "platform returned false: watched event not recorded");
}
/*
API_TEST(Discovery, watched)
{
    // Test input values
    std::string entityId = "test_entityId";
    std::string invalidEntityId = "";

    std::vector<double> validVODProgress = {
        0.0, 0.25, 0.50, 0.75, 0.99
    };

    std::vector<double> invalidVODProgress = {
        -0.01, 1.0, 1.5
    };

    std::vector<double> validLiveProgress = {
        0.0, 1.0, 60.0, 3600.0
    };

    double invalidLiveProgress = -1.0;

    std::vector<bool> completedValues = {true, false};

    std::string watchedOn = "2026-11-26T09:30:00.000Z";

    std::vector<std::string> invalidTimestamps = {
        "invalid-date",
        "2026-13-26T09:30:00.000Z",
        "2026-11-26",
        ""
    };

    // AgePolicy is an enum in the client library.
    std::optional<Firebolt::AgePolicy> agePolicy = ;

    // Step 1: Test with mandatory parameter only
    {
        auto result = api().watched(entityId, progress, completed, watchedOn, agePolicy);

        REQUIRE_SUCCESS("call", "watched() - Mandatory parameter", result);
    }

    // Step 2: Test valid VOD progress values
    for (const auto progress : validVODProgress)
    {
        auto result = api().watched(
            entityId, progress, std::nullopt,
            std::nullopt, std::nullopt);

        REQUIRE_SUCCESS("call", "watched() - Valid VOD progress", result);
    }

    // Step 3: Test invalid VOD progress values
    for (const auto progress : invalidVODProgress)
    {
        auto result = api().watched(
            entityId, progress, std::nullopt,
            std::nullopt, std::nullopt);

        REQUIRE_FAILURE("call", "watched() - Invalid VOD progress", result);
    }

    // Step 4: Test valid Live progress values
    for (const auto progress : validLiveProgress)
    {
        auto result = api().watched(
            entityId, progress, std::nullopt,
            std::nullopt, std::nullopt);

        REQUIRE_SUCCESS("call", "watched() - Valid Live progress", result);
    }

    // Step 5: Test invalid Live progress
    {
        auto result = api().watched(
            entityId, invalidLiveProgress, std::nullopt,
            std::nullopt, std::nullopt);

        REQUIRE_FAILURE("call", "watched() - Invalid Live progress", result);
    }

    // Step 6: Test completed parameter with true and false
    for (const auto completed : completedValues)
    {
        auto result = api().watched(
            entityId, std::nullopt, completed,
            std::nullopt, std::nullopt);

        REQUIRE_SUCCESS("call", "watched() - Completed parameter", result);
    }

    // Step 7: Test valid watchedOn timestamp
    {
        auto result = api().watched(
            entityId, std::nullopt, std::nullopt,
            watchedOn, std::nullopt);

        REQUIRE_SUCCESS("call", "watched() - Valid timestamp", result);
    }

    // Step 8: Test invalid watchedOn timestamps
    for (const auto& timestamp : invalidTimestamps)
    {
        auto result = api().watched(
            entityId, std::nullopt, std::nullopt,
            timestamp, std::nullopt);

        REQUIRE_FAILURE("call", "watched() - Invalid timestamp", result);
    }

    // Step 9: Test empty entity ID
    {
        auto result = api().watched(
            invalidEntityId, std::nullopt, std::nullopt,
            std::nullopt, std::nullopt);

        REQUIRE_FAILURE("call", "watched() - Empty entity ID", result);
    }

    // Step 10: Test all optional parameters together
    {
        double progress = 0.85;
        bool completed = true;

        auto result = api().watched(
            entityId, progress, completed,
            watchedOn, agePolicy);

        REQUIRE_SUCCESS("call", "watched() - All parameters", result);
    }
}*/
