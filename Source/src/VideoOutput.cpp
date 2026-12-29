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
// Live-device GoogleTest for the Firebolt VideoOutput interface.
//
// Every test hits the REAL Firebolt API through the real transport (the shared
// IFireboltAccessor connected in main.cpp using FIREBOLT_ENDPOINT). Each API is
// covered by its own TEST_F so a failure points at the exact method.
//
// Covered VideoOutput APIs:
//   resolution,        onResolutionChanged
//   hdcp,              onHdcpChanged
//   cecState,          onCecStateChanged
//   refreshRate,       onRefreshRateChanged
//   colorDepth, colorFormat, colorimetry, dynamicRange, quantizationRange
//
// These only read the value and check it is valid, and subscribe/unsubscribe
// to the events. The tests that change the device state through Thunder and
// check the values and events that follow are in VideoOutput_Functional.cpp.
// -----------------------------------------------------------------------------

#include "VideoOutput.h"
#include "VideoOutput_Common.h"
#include <string>

namespace
{
namespace VO = Firebolt::VideoOutput;

using vo_common::findStandardResolution;
using vo_common::toString;

// -------- enum -> printable string helpers --------
const char* toString(VO::ColorDepthValue v)
{
    switch (v)
    {
    case VO::ColorDepthValue::D0:
        return "0";
    case VO::ColorDepthValue::D8:
        return "8";
    case VO::ColorDepthValue::D10:
        return "10";
    case VO::ColorDepthValue::D12:
        return "12";
    }
    return "UNKNOWN";
}

const char* toString(VO::ColorFormatValue v)
{
    switch (v)
    {
    case VO::ColorFormatValue::None:
        return "None";
    case VO::ColorFormatValue::Rgb444:
        return "Rgb444";
    case VO::ColorFormatValue::Ycbcr420:
        return "Ycbcr420";
    case VO::ColorFormatValue::Ycbcr422:
        return "Ycbcr422";
    case VO::ColorFormatValue::Ycbcr444:
        return "Ycbcr444";
    }
    return "UNKNOWN";
}

const char* toString(VO::OutputColorimetry v)
{
    switch (v)
    {
    case VO::OutputColorimetry::Bt2020rgb:
        return "Bt2020rgb";
    case VO::OutputColorimetry::Bt2020ycc:
        return "Bt2020ycc";
    case VO::OutputColorimetry::Bt709:
        return "Bt709";
    case VO::OutputColorimetry::None:
        return "None";
    case VO::OutputColorimetry::Oprgb:
        return "Oprgb";
    }
    return "UNKNOWN";
}

const char* toString(VO::DynamicRangeValue v)
{
    switch (v)
    {
    case VO::DynamicRangeValue::DolbyVision:
        return "DolbyVision";
    case VO::DynamicRangeValue::Hdr10:
        return "Hdr10";
    case VO::DynamicRangeValue::Hdr10plus:
        return "Hdr10plus";
    case VO::DynamicRangeValue::Hlg:
        return "Hlg";
    case VO::DynamicRangeValue::None:
        return "None";
    case VO::DynamicRangeValue::Sdr:
        return "Sdr";
    }
    return "UNKNOWN";
}

const char* toString(VO::HdcpState v)
{
    switch (v)
    {
    case VO::HdcpState::Direct:
        return "Direct";
    case VO::HdcpState::Hdcp14:
        return "Hdcp14";
    case VO::HdcpState::Hdcp22:
        return "Hdcp22";
    case VO::HdcpState::None:
        return "None";
    }
    return "UNKNOWN";
}

const char* toString(VO::QuantizationRangeValue v)
{
    switch (v)
    {
    case VO::QuantizationRangeValue::Full:
        return "Full";
    case VO::QuantizationRangeValue::Limited:
        return "Limited";
    case VO::QuantizationRangeValue::None:
        return "None";
    }
    return "UNKNOWN";
}
} // namespace

// -----------------------------------------------------------------------------
// resolution — current output resolution must be a standard HDMI mode.
// -----------------------------------------------------------------------------
// VideoOutput.resolution
// Parameters : None
// Returns : 'width': 'unsigned'
//           'height': 'unsigned'
API_TEST(VideoOutput, resolution)
{
    auto result = api().resolution();
    REQUIRE_SUCCESS("call", "VideoOutput.resolution()", result);
    const std::string actual =
        std::to_string(result->width) + "x" + std::to_string(result->height);
    PRINT_INFO("resolution", actual);
    const auto* standard = findStandardResolution(result->width, result->height);
    CHECK_TRUE_MSG(
        "standard-mode", standard != nullptr,
        standard != nullptr
            ? std::string("recognized ") + standard->name + " (" + actual + ")"
            : std::string("unrecognized resolution ") + actual);
}

// -----------------------------------------------------------------------------
// onResolutionChanged — subscribe must register and return a valid id.
// -----------------------------------------------------------------------------
// VideoOutput.onResolutionChanged
// Parameters : None
// Returns : 'width': 'unsigned'
//           'height': 'unsigned'
API_TEST(VideoOutput, onResolutionChanged)
{
    auto& v = api();

    auto sub = v.subscribeOnResolutionChanged(
        [](const VO::VideoOutputResolution&) { /* no-op listener */ });
    REQUIRE_SUCCESS("subscribe", "VideoOutput.subscribeOnResolutionChanged()", sub);
    PRINT_INFO("subscriptionId", *sub);

    auto un = v.unsubscribe(*sub);
    CHECK_SUCCESS("unsubscribe", "VideoOutput.unsubscribe(onResolutionChanged)", un);
}

// -----------------------------------------------------------------------------
// refreshRate — current output refresh rate must be a known value.
// -----------------------------------------------------------------------------
// VideoOutput.refreshRate
// Parameters : None
// Returns : 'value': 'enum'
API_TEST(VideoOutput, refreshRate)
{
    auto result = api().refreshRate();
    REQUIRE_SUCCESS("call", "VideoOutput.refreshRate()", result);
    const std::string value = toString(*result);
    PRINT_INFO("refreshRate", value + " Hz");
    CHECK_TRUE("known-enum", value != "UNKNOWN");
}

// -----------------------------------------------------------------------------
// onRefreshRateChanged — subscribe must register and return a valid id.
// -----------------------------------------------------------------------------
// VideoOutput.onRefreshRateChanged
// Parameters : None
// Returns : 'value': 'enum'
API_TEST(VideoOutput, onRefreshRateChanged)
{
    auto& v = api();

    auto sub = v.subscribeOnRefreshRateChanged(
        [](const VO::RefreshRateValue&) { /* no-op listener */ });
    REQUIRE_SUCCESS("subscribe", "VideoOutput.subscribeOnRefreshRateChanged()", sub);
    PRINT_INFO("subscriptionId", *sub);

    auto un = v.unsubscribe(*sub);
    CHECK_SUCCESS("unsubscribe", "VideoOutput.unsubscribe(onRefreshRateChanged)", un);
}

// -----------------------------------------------------------------------------
// cecState — HDMI-CEC state must be a known value.
// -----------------------------------------------------------------------------
// VideoOutput.cecState
// Parameters : None
// Returns : 'value': 'enum'
API_TEST(VideoOutput, cecState)
{
    auto result = api().cecState();
    REQUIRE_SUCCESS("call", "VideoOutput.cecState()", result);
    const std::string value = toString(*result);
    PRINT_INFO("cecState", value);
    CHECK_TRUE("known-enum", value != "UNKNOWN");
}

// -----------------------------------------------------------------------------
// onCecStateChanged — subscribe must register and return a valid id.
// -----------------------------------------------------------------------------
// VideoOutput.onCecStateChanged
// Parameters : None
// Returns : 'value': 'enum'
API_TEST(VideoOutput, onCecStateChanged)
{
    auto& v = api();

    auto sub = v.subscribeOnCecStateChanged(
        [](const VO::CecStateValue&) { /* no-op listener */ });
    REQUIRE_SUCCESS("subscribe", "VideoOutput.subscribeOnCecStateChanged()", sub);
    PRINT_INFO("subscriptionId", *sub);

    auto un = v.unsubscribe(*sub);
    CHECK_SUCCESS("unsubscribe", "VideoOutput.unsubscribe(onCecStateChanged)", un);
}

// -----------------------------------------------------------------------------
// hdcp — negotiated HDCP state.
// -----------------------------------------------------------------------------
// VideoOutput.hdcp
// Parameters : None
// Returns : 'value': 'enum'
API_TEST(VideoOutput, hdcp)
{
    auto result = api().hdcp();
    REQUIRE_SUCCESS("call", "VideoOutput.hdcp()", result);
    const std::string value = toString(*result);
    PRINT_INFO("hdcp", value);
    CHECK_TRUE("known-enum", value != "UNKNOWN");
}

// -----------------------------------------------------------------------------
// onHdcpChanged — subscribe must register and return a valid id.
// -----------------------------------------------------------------------------
// VideoOutput.onHdcpChanged
// Parameters : None
// Returns : 'value': 'enum'
API_TEST(VideoOutput, onHdcpChanged)
{
    auto& v = api();

    auto sub = v.subscribeOnHdcpChanged(
        [](const VO::HdcpState&) { /* no-op listener */ });
    REQUIRE_SUCCESS("subscribe", "VideoOutput.subscribeOnHdcpChanged()", sub);
    PRINT_INFO("subscriptionId", *sub);

    auto un = v.unsubscribe(*sub);
    CHECK_SUCCESS("unsubscribe", "VideoOutput.unsubscribe(onHdcpChanged)", un);
}

// -----------------------------------------------------------------------------
// colorDepth — output color bit depth.
// -----------------------------------------------------------------------------
// VideoOutput.colorDepth
// Parameters : None
// Returns : 'value': 'enum'
API_TEST(VideoOutput, colorDepth)
{
    auto result = api().colorDepth();
    REQUIRE_SUCCESS("call", "VideoOutput.colorDepth()", result);
    const std::string value = toString(*result);
    PRINT_INFO("colorDepth", value + " bit");
    CHECK_TRUE("known-enum", value != "UNKNOWN");
}

// -----------------------------------------------------------------------------
// colorFormat — output chroma/color format.
// -----------------------------------------------------------------------------
// VideoOutput.colorFormat
// Parameters : None
// Returns : 'value': 'enum'
API_TEST(VideoOutput, colorFormat)
{
    auto result = api().colorFormat();
    REQUIRE_SUCCESS("call", "VideoOutput.colorFormat()", result);
    const std::string value = toString(*result);
    PRINT_INFO("colorFormat", value);
    CHECK_TRUE("known-enum", value != "UNKNOWN");
}

// -----------------------------------------------------------------------------
// colorimetry — output colorimetry standard.
// -----------------------------------------------------------------------------
// VideoOutput.colorimetry
// Parameters : None
// Returns : 'value': 'enum'
API_TEST(VideoOutput, colorimetry)
{
    auto result = api().colorimetry();
    REQUIRE_SUCCESS("call", "VideoOutput.colorimetry()", result);
    const std::string value = toString(*result);
    PRINT_INFO("colorimetry", value);
    CHECK_TRUE("known-enum", value != "UNKNOWN");
}

// -----------------------------------------------------------------------------
// dynamicRange — output dynamic range (SDR/HDR variants).
// -----------------------------------------------------------------------------
// VideoOutput.dynamicRange
// Parameters : None
// Returns : 'value': 'enum'
API_TEST(VideoOutput, dynamicRange)
{
    auto result = api().dynamicRange();
    REQUIRE_SUCCESS("call", "VideoOutput.dynamicRange()", result);
    const std::string value = toString(*result);
    PRINT_INFO("dynamicRange", value);
    CHECK_TRUE("known-enum", value != "UNKNOWN");
}

// -----------------------------------------------------------------------------
// quantizationRange — output quantization range.
// -----------------------------------------------------------------------------
// VideoOutput.quantizationRange
// Parameters : None
// Returns : 'value': 'enum'
API_TEST(VideoOutput, quantizationRange)
{
    auto result = api().quantizationRange();
    REQUIRE_SUCCESS("call", "VideoOutput.quantizationRange()", result);
    const std::string value = toString(*result);
    PRINT_INFO("quantizationRange", value);
    CHECK_TRUE("known-enum", value != "UNKNOWN");
}
