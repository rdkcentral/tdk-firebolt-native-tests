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

#include <string>
#include <vector>

// -----------------------------------------------------------------------------
// Helper to read and change the HDMI output resolution through Thunder
// (org.rdk.DisplaySettings) over plain HTTP JSON-RPC. No Firebolt or curl
// dependency, so any test can include this header.
//
// Environment overrides (all optional):
//   THUNDER_HOST (127.0.0.1)  VIDEO_DISPLAY (HDMI0)
//   THUNDER_TOKEN (bearer token)
// Thunder port: yaml device.thunderPort, else 9998 (a note is printed).
//   RES_SETTLE_MS (5000)      how long setCurrentResolution waits for the
//                             new resolution to be reported
// -----------------------------------------------------------------------------
namespace ResolutionHelper
{

// Returns the supported resolution tokens, e.g. {"480p", "720p60", "1080p60"}.
// Returns an empty list if Thunder is unreachable or reports none.
std::vector<std::string> getSupportedResolutions();

// Reads the current resolution. On success fills the token (e.g. "1080p60")
// and the pixel size, and returns true.
bool getCurrentResolution(std::string& name, long& width, long& height);

// Convenience form: returns just the token, or "" on failure.
std::string getCurrentResolution();

// Sets the resolution (e.g. "480p"), then calls getCurrentResolution() until
// it reports the requested token or the timeout expires.
// Returns true only if the new resolution is confirmed.
// timeoutMs <= 0 uses RES_SETTLE_MS (default 5000).
bool setCurrentResolution(const std::string& resolution, int timeoutMs = 0);

// Thunder port in use (yaml device.thunderPort, else 9998).
int getThunderPort();

// True if Thunder DisplaySettings answered a request (use to skip tests when
// the service is not available).
bool isThunderReachable();

} // namespace ResolutionHelper
