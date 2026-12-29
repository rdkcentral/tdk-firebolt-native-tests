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
// Live-device test for the Firebolt Actions interface.
//
// Covered Actions APIs:
//   intent, subscribeOnIntent ("onIntent"),
//   subscribeOnIntentChanged ("onIntentChanged"), start
//
// Builds against both shapes of the client's Intent (see Actions.h):
//   older : intent is JSON text            newer : intent is {action, context{source}}
//
// Actions.start() hands an intent to another app, so it can change what is on
// the screen. The test only sends a real intent when one is set in the yaml:
//   actions:
//     startIntent: '<intent as JSON text>'   # older client
//     startAction: "<action>"                # newer client
//     startSource: "<context source>"        # newer client, optional
//     handlerAppId: "<app id>"               # optional
// Without it the platform call is skipped (an INFO line is logged).
// -----------------------------------------------------------------------------

#include "Actions.h"
#include "firebolt/actions.h"
#include <optional>
#include <string>

namespace ac = actions_compat;

// -----------------------------------------------------------------------------
// intent — the intent the app was started with, and its id.
// -----------------------------------------------------------------------------
// Actions.intent
// Parameters : None
// Returns : 'intentId': 'unsigned'
//           'intent': 'json'
API_TEST(Actions, intent)
{
    // Step 1: Call Actions.intent(). A device that has delivered no intent
    // answers {"intent":{},"intentId":0}, which the newer client reports as an error.
    Firebolt::Result<Firebolt::Actions::Intent> result = api().intent();

    // The client cannot parse that empty intent and reports -32602 (Cannot parse
    // response data). The test fails, with a message that explains the cause.
    constexpr int kCannotParse = -32602;
    if (!result && static_cast<int>(result.error()) == kCannotParse)
    {
        CHECK_TRUE_MSG("call", false,
                       "Actions.intent() failed with parse error -32602 (Cannot parse response data): "
                       "the device returned an empty intent {\"intent\":{},\"intentId\":0} with no 'action' "
                       "field, so no intent has been delivered to this app. Launch the app with an "
                       "intent (e.g. Actions.start) and re-run");
        PRINT_INFO("intent", "{\"intentId\": 0, \"intent\": {}}");
        return;
    }
    REQUIRE_RESULT("call", "Actions.intent()", result);

    // Step 2: Report the intentId
    CHECK_TRUE_MSG("intentId-valid", true,
                   "intentId: " + std::to_string(result->intentId));

    // Step 3: Validate the intent (JSON text on older clients, action on newer ones)
    const std::string text = ac::actionText(*result, 0);
    const std::string label = ac::kStructured ? "action" : "intent";
    PRINT_INFO(label, shorten(text));
    CHECK_TRUE_MSG("intent-valid", !text.empty(),
                   text.empty() ? label + " is empty" : label + ": " + shorten(text));

    // Step 4: When the intent has a context, its source must not be empty
    if (ac::hasContext(*result, 0))
    {
        const std::string source = ac::sourceText(*result, 0);
        CHECK_TRUE_MSG("source-non-empty", !source.empty(),
                       source.empty() ? std::string("context is present but source is missing or empty")
                                      : "context source '" + source + "'");
    }
}
// -----------------------------------------------------------------------------
// onIntent — subscribe must register and return a valid id.
// -----------------------------------------------------------------------------
// Actions.onIntent
// Parameters : None
// Returns : 'intentId': 'unsigned'
//           'intent': 'json'
API_TEST(Actions, onIntent)
{
    auto& a = api();

    // Step 1 : Subscribe with a no-op listener and make sure it registers
    auto sub = a.subscribeOnIntent([](const Firebolt::Actions::Intent&) { /* no-op listener */ });
    REQUIRE_SUCCESS("subscribe", "Actions.subscribeOnIntent()", sub);
    PRINT_INFO("subscriptionId", *sub);

    // Step 2 : Unsubscribe again
    auto un = a.unsubscribe(*sub);
    CHECK_SUCCESS("unsubscribe", "Actions.unsubscribe(onIntent)", un);
}

// -----------------------------------------------------------------------------
// onIntentChanged — same event as onIntent under its alternate name.
// -----------------------------------------------------------------------------
// Actions.onIntent (tested as onIntentChanged)
// Parameters : None
// Returns : 'intentId': 'unsigned'
//           'intent': 'json'
API_TEST(Actions, onIntentChanged)
{
    auto& a = api();

    // Step 1 : Subscribe with a no-op listener and make sure it registers
    auto sub = a.subscribeOnIntentChanged([](const Firebolt::Actions::Intent&) { /* no-op listener */ });
    REQUIRE_SUCCESS("subscribe", "Actions.subscribeOnIntentChanged()", sub);
    PRINT_INFO("subscriptionId", *sub);

    // Step 2 : Unsubscribe again
    auto un = a.unsubscribe(*sub);
    CHECK_SUCCESS("unsubscribe", "Actions.unsubscribe(onIntentChanged)", un);
}

// -----------------------------------------------------------------------------
// start — hands an intent to the platform, optionally naming the app that
// should handle it.
// -----------------------------------------------------------------------------
// Actions.start
// Parameters : 'intent': 'json'
//              'handlerAppId': 'string (optional)'
// Returns : None
API_TEST(Actions, start)
{
    // Step 1 : Read the intent to send from the yaml
    //          (skipped when not set, because it can launch another app)
    const std::string text = apitest::config("actions", "startIntent");
    const std::string action = apitest::config("actions", "startAction");
    const std::string source = apitest::config("actions", "startSource");
    const std::string handler = apitest::config("actions", "handlerAppId");

    const bool configured = ac::kStructured ? !action.empty() : !text.empty();
    if (!configured)
    {
        PRINT_INFO("start-intent",
                   std::string(ac::kStructured ? "actions.startAction" : "actions.startIntent") +
                       " not set in yaml, platform call skipped");
        return;
    }
    const ac::IntentArg intent = ac::makeIntent<ac::IntentArg>(text, action, source);
    std::optional<std::string> handlerId;
    if (!handler.empty())
    {
        handlerId = handler;
    }

    // Step 2 : The platform must accept it
    auto started = api().start(intent, handlerId);
    const bool startOk = static_cast<bool>(started);
    std::string accepted = ac::kStructured ? "platform accepted action '" + action + "'"
                                           : "platform accepted the intent (" +
                                                 std::to_string(text.size()) + " chars)";
    if (ac::kStructured && !source.empty())
    {
        accepted += " (source '" + source + "')";
    }
    if (!handler.empty())
    {
        accepted += " for handler '" + handler + "'";
    }
    CHECK_TRUE_MSG("start-intent", startOk,
                   startOk ? accepted
                           : "Actions.start() failed: error=" +
                                 std::to_string(static_cast<int>(started.error())));
}
