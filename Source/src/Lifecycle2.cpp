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
// Live-device test for the Firebolt Lifecycle interface (Firebolt::Lifecycle).
//
// L1 (one test per API): state, onStateChanged, close
//
// close(): one test loops over every CloseType (DEACTIVATE, KILL_REACTIVATE,
// KILL_RELOAD, UNLOAD). Later iterations kill or unload the app, so the test
// is defined last and UNLOAD runs last.
// -----------------------------------------------------------------------------

#include "Lifecycle2.h"

#include <chrono>
#include <string>
#include <thread>
#include <vector>

// -----------------------------------------------------------------------------
// state — current lifecycle state of the app.
// -----------------------------------------------------------------------------
// Lifecycle2.state
// Parameters : None
// Returns : 'value': 'enum'
API_TEST(Lifecycle2, state)
{
    // Step 1 : Call Lifecycle.state() and make sure the call succeeded
    auto result = api().state();
    REQUIRE_SUCCESS("call", "Lifecycle.state()", result);

    // Step 2 : Report the state
    PRINT_INFO("state", toString(*result));

    // Step 3 : Verify it is one of the defined states
    const bool known = isKnownState(*result);
    CHECK_TRUE_MSG("known-state", known,
                   known ? toString(*result) + " is a defined lifecycle state"
                         : toString(*result) + " is not a defined lifecycle state");

    // Step 4 : A running app that is answering a request cannot be terminating
    const bool running = *result != Firebolt::Lifecycle::LifecycleState::TERMINATING;
    CHECK_TRUE_MSG("not-terminating", running,
                   running ? std::string("app is not terminating")
                           : std::string("state is TERMINATING while the app is still answering"));

    // Step 5 : Verify a second read returns the same state
    auto second = api().state();
    const bool stable = static_cast<bool>(second) && *second == *result;
    CHECK_TRUE_MSG("stable", stable,
                   stable ? "same state (" + toString(*result) + ") on second read"
                          : std::string("second read differs or failed"));
}

// -----------------------------------------------------------------------------
// onStateChanged — subscribe must register and return a valid id.
// -----------------------------------------------------------------------------
// Lifecycle2.onStateChanged
// Parameters : None
// Returns : 'change': 'list of one lifecycle state change'
//           'oldState': 'enum'
//           'newState': 'enum'
API_TEST(Lifecycle2, onStateChanged)
{
    auto& lc = api();

    // Step 1 : Subscribe with a no-op listener and make sure it registers
    auto sub = lc.subscribeOnStateChanged(
        [](const std::vector<Firebolt::Lifecycle::StateChange>&) { /* no-op listener */ });
    REQUIRE_SUCCESS("subscribe", "Lifecycle.subscribeOnStateChanged()", sub);
    PRINT_INFO("subscriptionId", *sub);

    // Step 2 : Unsubscribe again
    auto un = lc.unsubscribe(*sub);
    CHECK_SUCCESS("unsubscribe", "Lifecycle.unsubscribe(onStateChanged)", un);
}

// -----------------------------------------------------------------------------
// close — one test that loops over every CloseType. Defined last: these leave
// the app deactivated, killed or unloaded, so UNLOAD is the final iteration.
//   DEACTIVATE      : app is deactivated (if active)
//   KILL_REACTIVATE : app is killed, reloaded, then activated
//   KILL_RELOAD     : app is killed, then reloaded to PAUSED or SUSPENDED
//   UNLOAD          : app is deactivated and terminated
//
// Waits are kept short (2 s per type, at most 5 s more for KILL_REACTIVATE) so
// the whole loop stays within the runner's per-test timeout.
// After a close the device may answer state() with "unloaded", which the v0.7.0
// client cannot parse. That is expected and is reported, not treated as a failure.
// -----------------------------------------------------------------------------
// Lifecycle2.close
// Parameters : 'type': 'enum'
// Returns : None
API_TEST(Lifecycle2, close)
{
    using Firebolt::Lifecycle::CloseType;
    using Firebolt::Lifecycle::LifecycleState;

    struct Case
    {
        CloseType type;
        const char* name;
    };
    const Case cases[] = {
        {CloseType::DEACTIVATE, "DEACTIVATE"},
        {CloseType::KILL_REACTIVATE, "KILL_REACTIVATE"},
        {CloseType::KILL_RELOAD, "KILL_RELOAD"},
        {CloseType::UNLOAD, "UNLOAD"},
    };

    auto& lc = api();
    for (const auto& c : cases)
    {
        const std::string name = c.name;
        const std::string label = "close(" + name + ")";

        // Step 1 : Record the state before closing
        auto before = lc.state();
        const bool wasActive = before && *before == LifecycleState::ACTIVE;
        PRINT_INFO(name + " state-before", before ? toString(*before) : std::string("not readable"));

        // Step 2 : Call close with this type and make sure the call succeeded
        auto result = lc.close(c.type);
        const std::string what = "Lifecycle." + label;
        CHECK_SUCCESS(label, what.c_str(), result);
        if (!result)
        {
            continue;
        }

        // Step 3 : Give the platform time to act, then report the state
        std::this_thread::sleep_for(std::chrono::seconds(2));
        auto after = lc.state();
        PRINT_INFO(name + " state-after",
                   after ? toString(*after)
                         : std::string("not readable: the app is unloaded/terminated (device state payload "
                                       "'unloaded' is not parsed by the client)"));

        // Step 4 : KILL_REACTIVATE must bring the app back to ACTIVE. Only
        // verifiable when the app was ACTIVE before the close; a process the
        // platform never activated (e.g. stays INITIALIZING) has nothing to return to.
        if (c.type != CloseType::KILL_REACTIVATE)
        {
            continue;
        }
        if (!wasActive)
        {
            PRINT_INFO(name + " reactivated",
                       "not verified: app was " + (before ? toString(*before) : std::string("unknown")) +
                           " before close, not ACTIVE, so there is no ACTIVE state to return to");
            continue;
        }
        bool active = false;
        for (int i = 0; i < 10 && !active; ++i)
        {
            auto s = lc.state();
            active = s && *s == LifecycleState::ACTIVE;
            if (!active)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
            }
        }
        CHECK_TRUE_MSG(name + " reactivated", active,
                       active ? std::string("state is ACTIVE")
                              : std::string("state did not return to ACTIVE within 5 s"));
    }
}

