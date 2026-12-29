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

#pragma once

#include "firebolt/firebolt.h"

#include <cstdint>
#include <sstream>
#include <string>

// Helpers shared by the VideoOutput and VideoOutput_Functional tests.
namespace vo_common
{
namespace VO = Firebolt::VideoOutput;

inline const char* toString(VO::CecStateValue v)
{
    switch (v)
    {
    case VO::CecStateValue::Active:
        return "Active";
    case VO::CecStateValue::Inactive:
        return "Inactive";
    case VO::CecStateValue::Unsupported:
        return "Unsupported";
    }
    return "UNKNOWN";
}

inline const char* toString(VO::RefreshRateValue v)
{
    switch (v)
    {
    case VO::RefreshRateValue::R0:
        return "0";
    case VO::RefreshRateValue::R23976:
        return "23.976";
    case VO::RefreshRateValue::R24:
        return "24";
    case VO::RefreshRateValue::R25:
        return "25";
    case VO::RefreshRateValue::R2997:
        return "29.97";
    case VO::RefreshRateValue::R30:
        return "30";
    case VO::RefreshRateValue::R50:
        return "50";
    case VO::RefreshRateValue::R5994:
        return "59.94";
    case VO::RefreshRateValue::R60:
        return "60";
    }
    return "UNKNOWN";
}

struct StandardResolution
{
    uint32_t width;
    uint32_t height;
    const char* name;
};

// Output modes a set-top box can drive over HDMI.
inline constexpr StandardResolution kStandardResolutions[] = {
    {640, 480, "480p (VGA)"},   {720, 480, "480p (SD)"},
    {720, 576, "576p (SD)"},    {1280, 720, "720p (HD)"},
    {1920, 1080, "1080p (FHD)"}, {3840, 2160, "2160p (UHD 4K)"},
};

inline const StandardResolution* findStandardResolution(uint32_t width, uint32_t height)
{
    for (const auto& s : kStandardResolutions)
    {
        if (s.width == width && s.height == height)
        {
            return &s;
        }
    }
    return nullptr;
}

inline std::string resolutionText(const VO::VideoOutputResolution& r)
{
    std::ostringstream os;
    os << r.width << "x" << r.height;
    return os.str();
}
} // namespace vo_common
