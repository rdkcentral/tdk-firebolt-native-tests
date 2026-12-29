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
// Functional tests for the Firebolt VideoOutput interface.
//
// These tests change the device state through Thunder (DisplaySettings
// resolution, HdmiCecSource) and check that the Firebolt API and its change
// events report the new state. They run only with --enable-thunder.
//
// Covered VideoOutput APIs:
//   resolution,        onResolutionChanged
//   cecState,          onCecStateChanged
//   refreshRate,       onRefreshRateChanged
// -----------------------------------------------------------------------------

#include "VideoOutput_Functional.h"
#include "VideoOutput_Common.h"
#include "ResolutionHelper.h"
#include "CecHelper.h"
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <chrono>
#include <thread>
#include <cctype>
#include <condition_variable>
#include <mutex>
#include <set>
#include <vector>

namespace
{
namespace VO = Firebolt::VideoOutput;

// -------- enum -> printable string helpers --------
using vo_common::findStandardResolution;
using vo_common::resolutionText;
using vo_common::toString;
} // namespace


// -----------------------------------------------------------------------------
// Resolution sweep shared by the resolution, refreshRate, onResolutionChanged
// and onRefreshRateChanged tests.
//
// Switching the HDMI output blanks the TV for a few seconds, so the box is
// walked through every supported resolution ONCE (the first test that needs it
// runs it) and each test then checks its own API against the recorded data.
// For every resolution the sweep sets it through DisplaySettings (confirmed by
// getCurrentResolution) and records what VideoOutput.resolution(),
// VideoOutput.refreshRate() and both change events reported. The original
// resolution is restored at the end.
// -----------------------------------------------------------------------------
namespace
{
constexpr int kSweepTimeoutMs = 5000; // per wait: API poll, each event
constexpr int kSweepPollMs = 200;

// Trailing digits of a Thunder token: "1080p60" -> "60", "1080i" -> "", "480p" -> "".
std::string tokenRate(const std::string& res)
{
    size_t i = res.size();
    while (i > 0 && std::isdigit(static_cast<unsigned char>(res[i - 1])))
    {
        --i;
    }
    return res.substr(i);
}

// Firebolt values accepted for a token's nominal rate. NTSC rates may come back
// as the fractional variant (60 -> 59.94), so both are accepted. An empty set
// means the token does not encode a rate.
std::set<VO::RefreshRateValue> expectedRates(const std::string& digits)
{
    using R = VO::RefreshRateValue;
    if (digits == "24")
    {
        return {R::R23976, R::R24};
    }
    if (digits == "30")
    {
        return {R::R2997, R::R30};
    }
    if (digits == "60")
    {
        return {R::R5994, R::R60};
    }
    if (digits == "25")
    {
        return {R::R25};
    }
    if (digits == "50")
    {
        return {R::R50};
    }
    return {};
}

std::string ratesToString(const std::set<VO::RefreshRateValue>& s)
{
    std::string out;
    for (auto r : s)
    {
        out += (out.empty() ? "" : "/");
        out += toString(r);
    }
    return out;
}

// What one resolution of the sweep produced.
struct SweepStep
{
    std::string token;
    bool setOk = false;      // DisplaySettings confirmed the new resolution
    bool thunderOk = false;  // getCurrentResolution() gave a size
    long expW = 0;           // size DisplaySettings reports
    long expH = 0;

    bool resApiOk = false;   // VideoOutput.resolution() call worked
    bool resMatched = false; // ... and equals expW x expH
    std::string fbSize;

    bool rateApiOk = false;  // VideoOutput.refreshRate() call worked
    VO::RefreshRateValue fbRate = VO::RefreshRateValue::R0;

    bool expectResEvent = false; // resolution changed (even if same size), so onResolutionChanged must fire
    bool resEventMatched = false;
    size_t resEventCount = 0;
    std::string resEventText;

    bool expectRateEvent = false; // rate changed, so onRefreshRateChanged must fire
    bool rateEventMatched = false;
    size_t rateEventCount = 0;
    std::string rateEventText;
};

struct SweepResult
{
    int port = 0;
    bool reachable = false;
    size_t supported = 0;
    std::string original;
    bool restoreAttempted = false;
    bool restored = false;
    bool resSubscribed = false;
    bool rateSubscribed = false;
    int resSubError = 0;
    int rateSubError = 0;
    std::vector<SweepStep> steps;
};

// Events delivered on the Firebolt callback thread.
struct EventLog
{
    std::mutex m;
    std::condition_variable cv;
    std::vector<VO::VideoOutputResolution> resolutions;
    std::vector<VO::RefreshRateValue> rates;
};

template <typename Fn>
void pollFor(int timeoutMs, Fn&& fn)
{
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    do
    {
        if (fn())
        {
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(kSweepPollMs));
    } while (std::chrono::steady_clock::now() < deadline);
}

// Runs the sweep the first time it is called, then returns the same data.
template <typename Api>
const SweepResult& runSweep(Api& api)
{
    static SweepResult out;
    static bool done = false;
    if (done)
    {
        return out;
    }
    done = true;

    // 1. Thunder and the supported list
    out.port = ResolutionHelper::getThunderPort();
    const std::vector<std::string> tokens = ResolutionHelper::getSupportedResolutions();
    out.reachable = ResolutionHelper::isThunderReachable();
    out.supported = tokens.size();
    if (!out.reachable || tokens.empty())
    {
        return out;
    }

    // 2. Starting point: resolution to restore, baseline for "did it change"
    out.original = ResolutionHelper::getCurrentResolution();
    long prevW = 0;
    long prevH = 0;
    std::string prevToken = out.original;
    VO::RefreshRateValue prevRate = VO::RefreshRateValue::R0;
    {
        auto r = api.resolution();
        if (r)
        {
            prevW = static_cast<long>((*r).width);
            prevH = static_cast<long>((*r).height);
        }
        auto f = api.refreshRate();
        if (f)
        {
            prevRate = *f;
        }
    }

    // 3. Subscribe to both change events
    EventLog ev;
    auto resSub = api.subscribeOnResolutionChanged(
        [&ev](const VO::VideoOutputResolution& r)
        {
            std::lock_guard<std::mutex> lk(ev.m);
            ev.resolutions.push_back(r);
            ev.cv.notify_all();
        });
    auto rateSub = api.subscribeOnRefreshRateChanged(
        [&ev](const VO::RefreshRateValue& v)
        {
            std::lock_guard<std::mutex> lk(ev.m);
            ev.rates.push_back(v);
            ev.cv.notify_all();
        });
    out.resSubscribed = static_cast<bool>(resSub);
    out.rateSubscribed = static_cast<bool>(rateSub);
    if (!out.resSubscribed)
    {
        out.resSubError = static_cast<int>(resSub.error());
    }
    if (!out.rateSubscribed)
    {
        out.rateSubError = static_cast<int>(rateSub.error());
    }

    // 4. Walk every supported resolution
    for (const std::string& token : tokens)
    {
        SweepStep st;
        st.token = token;

        size_t resBefore = 0;
        size_t rateBefore = 0;
        {
            std::lock_guard<std::mutex> lk(ev.m);
            resBefore = ev.resolutions.size();
            rateBefore = ev.rates.size();
        }

        // a. Set it (the helper confirms with getCurrentResolution())
        st.setOk = ResolutionHelper::setCurrentResolution(token);
        if (!st.setOk)
        {
            out.steps.push_back(st);
            continue;
        }

        // b. Size that DisplaySettings reports
        std::string curName;
        st.thunderOk = ResolutionHelper::getCurrentResolution(curName, st.expW, st.expH);
        if (!st.thunderOk)
        {
            out.steps.push_back(st);
            continue;
        }

        // c. VideoOutput.resolution() (may lag the switch)
        pollFor(kSweepTimeoutMs,
                [&]()
                {
                    auto r = api.resolution();
                    if (!r)
                    {
                        return false;
                    }
                    st.resApiOk = true;
                    st.fbSize = std::to_string((*r).width) + "x" + std::to_string((*r).height);
                    st.resMatched = static_cast<long>((*r).width) == st.expW &&
                                    static_cast<long>((*r).height) == st.expH;
                    return st.resMatched;
                });

        // d. VideoOutput.refreshRate() (may lag the switch)
        const std::set<VO::RefreshRateValue> want = expectedRates(tokenRate(token));
        pollFor(kSweepTimeoutMs,
                [&]()
                {
                    auto r = api.refreshRate();
                    if (!r)
                    {
                        return false;
                    }
                    st.rateApiOk = true;
                    st.fbRate = *r;
                    return want.empty() ? (st.fbRate != VO::RefreshRateValue::R0)
                                        : (want.count(st.fbRate) != 0);
                });

        // e. Events: only wait for one when the value really changed
        // Event expected whenever the resolution changed, even if width x height stayed the same
        st.expectResEvent = out.resSubscribed && (token != prevToken);
        st.expectRateEvent = out.rateSubscribed && st.rateApiOk && (st.fbRate != prevRate);
        {
            std::unique_lock<std::mutex> lk(ev.m);
            auto resMatch = [&]()
            {
                for (size_t i = resBefore; i < ev.resolutions.size(); ++i)
                {
                    if (static_cast<long>(ev.resolutions[i].width) == st.expW &&
                        static_cast<long>(ev.resolutions[i].height) == st.expH)
                    {
                        return true;
                    }
                }
                return false;
            };
            auto rateMatch = [&]()
            {
                for (size_t i = rateBefore; i < ev.rates.size(); ++i)
                {
                    if (ev.rates[i] == st.fbRate)
                    {
                        return true;
                    }
                }
                return false;
            };
            if (st.expectResEvent)
            {
                st.resEventMatched =
                    ev.cv.wait_for(lk, std::chrono::milliseconds(kSweepTimeoutMs), resMatch);
            }
            if (st.expectRateEvent)
            {
                st.rateEventMatched =
                    ev.cv.wait_for(lk, std::chrono::milliseconds(kSweepTimeoutMs), rateMatch);
            }
            st.resEventCount = ev.resolutions.size() - resBefore;
            if (st.resEventCount > 0)
            {
                const auto& last = ev.resolutions.back();
                st.resEventText = std::to_string(last.width) + "x" + std::to_string(last.height);
            }
            st.rateEventCount = ev.rates.size() - rateBefore;
            if (st.rateEventCount > 0)
            {
                st.rateEventText = toString(ev.rates.back());
            }
        }

        prevW = st.expW;
        prevH = st.expH;
        prevToken = token;
        if (st.rateApiOk)
        {
            prevRate = st.fbRate;
        }
        out.steps.push_back(st);
    }

    // 5. Restore the original resolution, then stop listening
    if (!out.original.empty())
    {
        out.restoreAttempted = true;
        out.restored = ResolutionHelper::setCurrentResolution(out.original);
    }
    if (out.resSubscribed)
    {
        api.unsubscribe(*resSub);
    }
    if (out.rateSubscribed)
    {
        api.unsubscribe(*rateSub);
    }
    return out;
}

// True when the sweep ran; otherwise `why` holds the reason (also used as the
// pass message).
bool sweepReady(const SweepResult& sw, std::string& why)
{
    const std::string port = std::to_string(sw.port);
    if (!sw.reachable)
    {
        why = "DisplaySettings not reachable via THUNDER_PORT " + port;
        return false;
    }
    if (sw.supported == 0)
    {
        why = "getSupportedResolutions returned an empty list";
        return false;
    }
    why = "swept " + std::to_string(sw.supported) + " resolution(s) via THUNDER_PORT " + port;
    return true;
}

// Non-empty when this resolution could not be set or read back.
std::string stepBlocker(const SweepStep& st)
{
    if (!st.setOk)
    {
        return "set " + st.token + " failed, DisplaySettings did not confirm it";
    }
    if (!st.thunderOk)
    {
        return "set " + st.token + " ok, but DisplaySettings getCurrentResolution failed";
    }
    return std::string();
}
} // namespace

// -----------------------------------------------------------------------------
// resolution — after each supported resolution is set through DisplaySettings,
// VideoOutput.resolution() must report the same width x height.
// -----------------------------------------------------------------------------
// VideoOutput.resolution
// Parameters : None
// Returns : 'width': 'unsigned'
//           'height': 'unsigned'
API_TEST(VideoOutput_Functional, resolution)
{
    if (!apitest::thunderEnabled())
    {
        auto result = api().resolution();
        REQUIRE_SUCCESS("call", "VideoOutput.resolution()", result);
        const auto& value = *result;
        const std::string actual = std::to_string(value.width) + "x" +
                                   std::to_string(value.height);
        PRINT_INFO("resolution", actual);
        const auto* standard =
            findStandardResolution(value.width, value.height);
        CHECK_TRUE_MSG(
            "standard-mode", standard != nullptr,
            standard != nullptr
                ? std::string("recognized ") + standard->name + " (" + actual + ")"
                : std::string("unrecognized resolution ") + actual);
        return;
    }

    // Step 1 : Run (or reuse) the resolution sweep; fail if Thunder is not usable
    const SweepResult& sw = runSweep(api());
    std::string why;
    const bool ready = sweepReady(sw, why);
    CHECK_TRUE_MSG("thunder-sweep", ready, why);
    if (!ready)
    {
        return;
    }

    // Step 2 : Verify VideoOutput.resolution() for every resolution that was set
    for (const SweepStep& st : sw.steps)
    {
        const std::string checkName = "Testing " + st.token;
        const std::string blocked = stepBlocker(st);
        if (!blocked.empty())
        {
            CHECK_TRUE_MSG(checkName, false, blocked);
            continue;
        }

        const std::string thunderSize = std::to_string(st.expW) + "x" + std::to_string(st.expH);
        std::string detail;
        if (st.resMatched)
        {
            detail = "setCurrentResolution " + thunderSize +
                     ", VideoOutput.resolution() " + st.fbSize;
        }
        else if (!st.resApiOk)
        {
            detail = "setCurrentResolution " + thunderSize +
                     ", VideoOutput.resolution() call failed";
        }
        else
        {
            detail = "setCurrentResolution " + thunderSize +
                     ", but VideoOutput.resolution() returned " + st.fbSize;
        }
        CHECK_TRUE_MSG(checkName, st.resMatched, detail);
    }

    // Step 3 : The sweep restored the original resolution
    if (sw.restoreAttempted)
    {
        CHECK_TRUE_MSG("restore-resolution", sw.restored,
                     sw.restored ? "restored " + sw.original
                                 : "could not restore " + sw.original +
                                       ", box may stay on the last resolution");
    }
}

// -----------------------------------------------------------------------------
// onResolutionChanged — subscribe must register, and the event must fire with
// the new width x height whenever the output size changes.
// -----------------------------------------------------------------------------
// VideoOutput.onResolutionChanged
// Parameters : None
// Returns : 'width': 'unsigned'
//           'height': 'unsigned'
API_TEST(VideoOutput_Functional, onResolutionChanged)
{
    auto& v = api();

    // Step 1 : Subscribe with a no-op listener and make sure it registers
    auto sub = v.subscribeOnResolutionChanged(
        [](const VO::VideoOutputResolution&) { /* no-op listener */ });
    REQUIRE_SUCCESS("subscribe",
                   "VideoOutput.subscribeOnResolutionChanged()", sub);
    PRINT_INFO("subscriptionId", *sub);

    // Step 2 : Unsubscribe again
    auto un = v.unsubscribe(*sub);
    CHECK_SUCCESS("unsubscribe",
                 "VideoOutput.unsubscribe(onResolutionChanged)", un);

    if (!apitest::thunderEnabled())
    {
        return;
    }

    // Step 3 : Run (or reuse) the resolution sweep; fail if Thunder is not usable
    const SweepResult& sw = runSweep(v);
    std::string why;
    const bool ready = sweepReady(sw, why);
    CHECK_TRUE_MSG("thunder-sweep", ready, why);
    if (!ready)
    {
        return;
    }
    CHECK_TRUE_MSG("sweep-subscribe", sw.resSubscribed,
                 sw.resSubscribed
                     ? std::string("listener registered for the sweep")
                     : "subscribeOnResolutionChanged failed during the sweep, error=" +
                           std::to_string(sw.resSubError));
    if (!sw.resSubscribed)
    {
        return;
    }

    // Step 4 : An event must arrive with the new size whenever the size changed
    for (const SweepStep& st : sw.steps)
    {
        const std::string checkName = "Testing " + st.token;
        const std::string blocked = stepBlocker(st);
        if (!blocked.empty())
        {
            CHECK_TRUE_MSG(checkName, false, blocked);
            continue;
        }

        const std::string expected = std::to_string(st.expW) + "x" + std::to_string(st.expH);
        if (!st.expectResEvent)
        {
            CHECK_TRUE_MSG(checkName, true,
                         "set " + st.token + " -> already on this resolution, no event required");
            continue;
        }

        std::string detail;
        if (st.resEventMatched)
        {
            detail = "set " + st.token + " -> onResolutionChanged " + expected;
        }
        else if (st.resEventCount == 0)
        {
            detail = "set " + st.token + " -> no onResolutionChanged event within " +
                     std::to_string(kSweepTimeoutMs) + " ms, expected " + expected;
        }
        else
        {
            detail = "set " + st.token + " -> onResolutionChanged returned " +
                     st.resEventText + ", expected " + expected;
        }
        CHECK_TRUE_MSG(checkName, st.resEventMatched, detail);
    }
}

// -----------------------------------------------------------------------------
// HDMI-CEC cycle shared by the cecState and onCecStateChanged tests.
//
// VideoOutput.cecState() tells whether the box output is being shown on the TV:
//   unsupported - CEC is not enabled
//   inactive    - CEC enabled, but the box is not the active source
//   active      - the TV is on and the box is the active source
// The cycle walks through all three, once (the first test that needs it runs
// it), and records what the API and the change event reported after each step:
//   1. HdmiCecSource.setEnabled(false)  -> Unsupported
//   2. HdmiCecSource.setEnabled(true)   -> Inactive
//   3. HdmiCecSource.performOTPAction   -> Active (one-touch-play wakes the TV
//                                          and makes the box the active source)
// The original CEC setting is restored at the end.
// -----------------------------------------------------------------------------
namespace
{
constexpr int kCecSetMs = 5000;   // wait for cecState after setEnabled
constexpr int kCecOtpMs = 10000;  // wait for cecState after performOTPAction (TV wake-up is slow)
constexpr int kCecEventMs = 5000; // wait for onCecStateChanged

struct CecStep
{
    std::string action;
    VO::CecStateValue want = VO::CecStateValue::Unsupported;
    bool actionOk = false; // HdmiCecSource call worked (and was confirmed)
    bool apiOk = false;    // VideoOutput.cecState() call worked
    bool matched = false;  // ... and equals `want`
    VO::CecStateValue got = VO::CecStateValue::Unsupported;
    bool activeKnown = false; // getActiveSourceStatus answered (for the report)
    bool activeSource = false;
    bool expectEvent = false; // state changed, so onCecStateChanged must fire
    bool eventMatched = false;
    size_t eventCount = 0;
    VO::CecStateValue lastEvent = VO::CecStateValue::Unsupported;
};

struct CecCycle
{
    int port = 0;
    bool haveOriginal = false;
    bool original = false;
    bool subscribed = false;
    int subError = 0;
    bool restoreAttempted = false;
    bool restored = false;
    std::vector<CecStep> steps;
};

// Runs the cycle the first time it is called, then returns the same data.
template <typename Api>
const CecCycle& runCecCycle(Api& api)
{
    static CecCycle out;
    static bool done = false;
    if (done)
    {
        return out;
    }
    done = true;

    // 1. HdmiCecSource must answer; remember the current setting to restore it
    out.port = ResolutionHelper::getThunderPort();
    out.haveOriginal = CecHelper::getEnabled(out.original);
    if (!out.haveOriginal)
    {
        return out;
    }

    // 2. Listener that records every onCecStateChanged event
    std::mutex m;
    std::condition_variable cv;
    std::vector<VO::CecStateValue> events;
    auto sub = api.subscribeOnCecStateChanged(
        [&](const VO::CecStateValue& s)
        {
            std::lock_guard<std::mutex> lk(m);
            events.push_back(s);
            cv.notify_all();
        });
    out.subscribed = static_cast<bool>(sub);
    if (!out.subscribed)
    {
        out.subError = static_cast<int>(sub.error());
    }

    // 3. One step: do the action, wait for cecState == want, wait for the event
    auto runStep = [&](const std::string& label, VO::CecStateValue want, int pollMs, auto action)
    {
        CecStep st;
        st.action = label;
        st.want = want;

        // State before the action tells whether an event is due
        bool havePre = false;
        VO::CecStateValue pre = VO::CecStateValue::Unsupported;
        {
            auto r = api.cecState();
            if (r)
            {
                havePre = true;
                pre = *r;
            }
        }
        size_t before = 0;
        {
            std::lock_guard<std::mutex> lk(m);
            before = events.size();
        }

        st.actionOk = action();
        if (!st.actionOk)
        {
            out.steps.push_back(st);
            return;
        }

        // VideoOutput.cecState() (may lag the change)
        pollFor(pollMs,
                [&]()
                {
                    auto r = api.cecState();
                    if (!r)
                    {
                        return false;
                    }
                    st.apiOk = true;
                    st.got = *r;
                    st.matched = (st.got == want);
                    return st.matched;
                });

        // Active-source status, only shown in the report
        bool active = false;
        st.activeKnown = CecHelper::getActiveSourceStatus(active);
        st.activeSource = active;

        // Event: only wait for one when the state really changed
        st.expectEvent = out.subscribed && havePre && pre != want;
        {
            std::unique_lock<std::mutex> lk(m);
            auto match = [&]()
            {
                for (size_t i = before; i < events.size(); ++i)
                {
                    if (events[i] == want)
                    {
                        return true;
                    }
                }
                return false;
            };
            if (st.expectEvent)
            {
                st.eventMatched =
                    cv.wait_for(lk, std::chrono::milliseconds(kCecEventMs), match);
            }
            st.eventCount = events.size() - before;
            if (st.eventCount > 0)
            {
                st.lastEvent = events.back();
            }
        }
        out.steps.push_back(st);
    };

    runStep("setEnabled(false)", VO::CecStateValue::Unsupported, kCecSetMs,
            []() { return CecHelper::setEnabled(false); });
    runStep("setEnabled(true)", VO::CecStateValue::Inactive, kCecSetMs,
            []() { return CecHelper::setEnabled(true); });
    runStep("performOTPAction", VO::CecStateValue::Active, kCecOtpMs,
            []() { return CecHelper::performOTPAction(); });

    // 4. Restore the original CEC setting, then stop listening
    out.restoreAttempted = true;
    out.restored = CecHelper::setEnabled(out.original);
    if (out.subscribed)
    {
        api.unsubscribe(*sub);
    }
    return out;
}

std::string activeText(const CecStep& st)
{
    return st.activeKnown ? (st.activeSource ? "true" : "false") : "unknown";
}
} // namespace

// -----------------------------------------------------------------------------
// cecState — HDMI-CEC state. Must follow the CEC cycle:
// disabled -> Unsupported, enabled -> Inactive, after one-touch-play -> Active.
// -----------------------------------------------------------------------------
// VideoOutput.cecState
// Parameters : None
// Returns : 'value': 'enum'
API_TEST(VideoOutput_Functional, cecState)
{
    // Step 1 : Current CEC state must be a known value
    auto result = api().cecState();
    REQUIRE_SUCCESS("call", "VideoOutput.cecState()", result);
    const std::string value = toString(*result);
    PRINT_INFO("cecState", value);
    CHECK_TRUE("known-enum", value != "UNKNOWN");

    if (!apitest::thunderEnabled())
    {
        const std::string expected =
            apitest::config("device", "cecState");
        if (expected.empty())
        {
            PRINT_INFO("matches-config",
                      "device.cecState not set in yaml; comparison skipped");
        }
        else
        {
            CHECK_TRUE_MSG("matches-config", value == expected,
                         "expected " + expected + ", got " + value);
        }
        return;
    }

    // Step 2 : Run (or reuse) the CEC cycle; fail if HdmiCecSource is not usable
    const CecCycle& cc = runCecCycle(api());
    CHECK_TRUE_MSG("hdmicec-source", cc.haveOriginal,
                 cc.haveOriginal
                     ? std::string("HdmiCecSource answered via THUNDER_PORT ") + std::to_string(cc.port)
                     : "HdmiCecSource not reachable via THUNDER_PORT " + std::to_string(cc.port));
    if (!cc.haveOriginal)
    {
        return;
    }

    // Step 3 : VideoOutput.cecState() after every step of the cycle
    for (const CecStep& st : cc.steps)
    {
        const std::string checkName = "Testing " + st.action;
        if (!st.actionOk)
        {
            CHECK_TRUE_MSG(checkName, false, st.action + " failed or HdmiCecSource did not confirm it");
            continue;
        }

        std::string detail;
        if (st.matched)
        {
            detail = st.action + " -> VideoOutput.cecState() " + toString(st.got) +
                     " (getActiveSourceStatus " + activeText(st) + ")";
        }
        else if (!st.apiOk)
        {
            detail = st.action + " -> VideoOutput.cecState() call failed";
        }
        else
        {
            detail = st.action + " -> VideoOutput.cecState() returned " + toString(st.got) +
                     ", expected " + toString(st.want) + " (getActiveSourceStatus " +
                     activeText(st) + ")";
        }
        CHECK_TRUE_MSG(checkName, st.matched, detail);
    }

    // Step 4 : The cycle restored the original CEC setting
    if (cc.restoreAttempted)
    {
        const std::string orig = cc.original ? "true" : "false";
        CHECK_TRUE_MSG("restore-cec", cc.restored,
                     cc.restored ? "restored enabled=" + orig
                                 : "could not restore enabled=" + orig);
    }
}

// -----------------------------------------------------------------------------
// onCecStateChanged — subscribe must register, and the event must fire with the
// new state whenever the CEC state changes (Unsupported / Inactive / Active).
// -----------------------------------------------------------------------------
// VideoOutput.onCecStateChanged
// Parameters : None
// Returns : 'value': 'enum'
API_TEST(VideoOutput_Functional, onCecStateChanged)
{
    auto& v = api();

    // Step 1 : Subscribe with a no-op listener and make sure it registers
    auto sub = v.subscribeOnCecStateChanged(
        [](const VO::CecStateValue&) { /* no-op listener */ });
    REQUIRE_SUCCESS("subscribe",
                   "VideoOutput.subscribeOnCecStateChanged()", sub);
    PRINT_INFO("subscriptionId", *sub);

    // Step 2 : Unsubscribe again
    auto un = v.unsubscribe(*sub);
    CHECK_SUCCESS("unsubscribe",
                 "VideoOutput.unsubscribe(onCecStateChanged)", un);

    if (!apitest::thunderEnabled())
    {
        return;
    }

    // Step 3 : Run (or reuse) the CEC cycle; fail if HdmiCecSource is not usable
    const CecCycle& cc = runCecCycle(v);
    CHECK_TRUE_MSG("hdmicec-source", cc.haveOriginal,
                 cc.haveOriginal
                     ? std::string("HdmiCecSource answered via THUNDER_PORT ") + std::to_string(cc.port)
                     : "HdmiCecSource not reachable via THUNDER_PORT " + std::to_string(cc.port));
    if (!cc.haveOriginal)
    {
        return;
    }
    CHECK_TRUE_MSG("sweep-subscribe", cc.subscribed,
                 cc.subscribed
                     ? std::string("listener registered for the CEC cycle")
                     : "subscribeOnCecStateChanged failed during the CEC cycle, error=" +
                           std::to_string(cc.subError));
    if (!cc.subscribed)
    {
        return;
    }

    // Step 4 : An event with the new state must arrive whenever the state changed
    for (const CecStep& st : cc.steps)
    {
        const std::string checkName = "Testing " + st.action;
        if (!st.actionOk)
        {
            CHECK_TRUE_MSG(checkName, false, st.action + " failed or HdmiCecSource did not confirm it");
            continue;
        }
        if (!st.expectEvent)
        {
            CHECK_TRUE_MSG(checkName, true,
                         st.action + " -> state did not change, no event required");
            continue;
        }

        std::string detail;
        if (st.eventMatched)
        {
            detail = st.action + " -> onCecStateChanged " + toString(st.want);
        }
        else if (st.eventCount == 0)
        {
            detail = st.action + " -> no onCecStateChanged event within " +
                     std::to_string(kCecEventMs) + " ms, expected " + toString(st.want);
        }
        else
        {
            detail = st.action + " -> onCecStateChanged returned " + toString(st.lastEvent) +
                     ", expected " + toString(st.want);
        }
        CHECK_TRUE_MSG(checkName, st.eventMatched, detail);
    }
}

// -----------------------------------------------------------------------------
// refreshRate — current output refresh rate, and after each supported
// resolution is set it must match the rate in the resolution name
// (e.g. 1080p60 -> 60 or 59.94, 720p50 -> 50).
// -----------------------------------------------------------------------------
// VideoOutput.refreshRate
// Parameters : None
// Returns : 'value': 'enum'
API_TEST(VideoOutput_Functional, refreshRate)
{
    // Step 1 : Current refresh rate must be a known value
    auto result = api().refreshRate();
    REQUIRE_SUCCESS("call", "VideoOutput.refreshRate()", result);
    const std::string value = toString(*result);
    PRINT_INFO("refreshRate", value + " Hz");
    CHECK_TRUE("known-enum", value != "UNKNOWN");

    if (!apitest::thunderEnabled())
    {
        return;
    }

    // Step 2 : Run (or reuse) the resolution sweep; fail if Thunder is not usable
    const SweepResult& sw = runSweep(api());
    std::string why;
    const bool ready = sweepReady(sw, why);
    CHECK_TRUE_MSG("thunder-sweep", ready, why);
    if (!ready)
    {
        return;
    }

    // Step 3 : Verify VideoOutput.refreshRate() for every resolution that was set
    for (const SweepStep& st : sw.steps)
    {
        const std::string checkName = "Testing " + st.token;
        const std::string blocked = stepBlocker(st);
        if (!blocked.empty())
        {
            CHECK_TRUE_MSG(checkName, false, blocked);
            continue;
        }
        if (!st.rateApiOk)
        {
            CHECK_TRUE_MSG(checkName, false,
                         "set " + st.token + " -> VideoOutput.refreshRate() call failed");
            continue;
        }

        const std::set<VO::RefreshRateValue> want = expectedRates(tokenRate(st.token));
        const bool rateOk = want.empty() ? (st.fbRate != VO::RefreshRateValue::R0)
                                         : (want.count(st.fbRate) != 0);
        const std::string wantText = want.empty()
                                         ? std::string("any non-zero rate (name has no rate)")
                                         : ratesToString(want) + " Hz";
        const std::string detail =
            rateOk ? "set " + st.token + " -> VideoOutput.refreshRate() " +
                         toString(st.fbRate) + " Hz (expected " + wantText + ")"
                   : "set " + st.token + " -> VideoOutput.refreshRate() returned " +
                         toString(st.fbRate) + " Hz, expected " + wantText;
        CHECK_TRUE_MSG(checkName, rateOk, detail);
    }
}

// -----------------------------------------------------------------------------
// onRefreshRateChanged — subscribe must register, and the event must fire with
// the new rate whenever the output refresh rate changes.
// -----------------------------------------------------------------------------
// VideoOutput.onRefreshRateChanged
// Parameters : None
// Returns : 'value': 'enum'
API_TEST(VideoOutput_Functional, onRefreshRateChanged)
{
    auto& v = api();

    // Step 1 : Subscribe with a no-op listener and make sure it registers
    auto sub = v.subscribeOnRefreshRateChanged(
        [](const VO::RefreshRateValue&) { /* no-op listener */ });
    REQUIRE_SUCCESS("subscribe",
                   "VideoOutput.subscribeOnRefreshRateChanged()", sub);
    PRINT_INFO("subscriptionId", *sub);

    // Step 2 : Unsubscribe again
    auto un = v.unsubscribe(*sub);
    CHECK_SUCCESS("unsubscribe",
                 "VideoOutput.unsubscribe(onRefreshRateChanged)", un);

    if (!apitest::thunderEnabled())
    {
        return;
    }

    // Step 3 : Run (or reuse) the resolution sweep; fail if Thunder is not usable
    const SweepResult& sw = runSweep(v);
    std::string why;
    const bool ready = sweepReady(sw, why);
    CHECK_TRUE_MSG("thunder-sweep", ready, why);
    if (!ready)
    {
        return;
    }
    CHECK_TRUE_MSG("sweep-subscribe", sw.rateSubscribed,
                 sw.rateSubscribed
                     ? std::string("listener registered for the sweep")
                     : "subscribeOnRefreshRateChanged failed during the sweep, error=" +
                           std::to_string(sw.rateSubError));
    if (!sw.rateSubscribed)
    {
        return;
    }

    // Step 4 : An event must arrive with the new rate whenever the rate changed
    for (const SweepStep& st : sw.steps)
    {
        const std::string checkName = "Testing " + st.token;
        const std::string blocked = stepBlocker(st);
        if (!blocked.empty())
        {
            CHECK_TRUE_MSG(checkName, false, blocked);
            continue;
        }
        if (!st.rateApiOk)
        {
            CHECK_TRUE_MSG(checkName, false,
                         "set " + st.token + " -> VideoOutput.refreshRate() call failed");
            continue;
        }

        const std::string expected = std::string(toString(st.fbRate)) + " Hz";
        if (!st.expectRateEvent)
        {
            CHECK_TRUE_MSG(checkName, true,
                         "set " + st.token + " -> rate stays " + expected +
                             ", no event required");
            continue;
        }

        std::string detail;
        if (st.rateEventMatched)
        {
            detail = "set " + st.token + " -> onRefreshRateChanged " + expected;
        }
        else if (st.rateEventCount == 0)
        {
            detail = "set " + st.token + " -> no onRefreshRateChanged event within " +
                     std::to_string(kSweepTimeoutMs) + " ms, expected " + expected;
        }
        else
        {
            detail = "set " + st.token + " -> onRefreshRateChanged returned " +
                     st.rateEventText + " Hz, expected " + expected;
        }
        CHECK_TRUE_MSG(checkName, st.rateEventMatched, detail);
    }
}
