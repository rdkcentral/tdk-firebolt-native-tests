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

// -----------------------------------------------------------------------------
// Helper to read and change HDMI-CEC on/off through Thunder
// (org.rdk.HdmiCecSource.setEnabled / getEnabled) over plain HTTP JSON-RPC.
// Same as: curl --data-binary '{"jsonrpc":"2.0","id":9,
//   "method":"org.rdk.HdmiCecSource.setEnabled","params":{"enabled":true}}'
//   http://127.0.0.1:9998/jsonrpc
//
// Port comes from ResolutionHelper::getThunderPort() (yaml
// device.thunderPort, else 9998). THUNDER_HOST and THUNDER_TOKEN are
// optional env variables.
// -----------------------------------------------------------------------------
namespace CecHelper
{

// True if Thunder answered a HdmiCecSource request.
bool isThunderReachable();

// Reads the current CEC setting. Returns false if the call failed.
bool getEnabled(bool& enabled);

// Sets CEC on/off, then calls getEnabled() until it reports the requested
// value or the timeout expires. Returns true only if the new value is
// confirmed. timeoutMs <= 0 uses 5000.
bool setEnabled(bool enabled, int timeoutMs = 0);

// Reads whether the box is the active source on the CEC bus.
// Returns false if the call failed.
bool getActiveSourceStatus(bool& active);

// One-touch-play: wakes the TV and makes the box the active source. Returns
// true if Thunder reports success; the resulting state is not verified here.
bool performOTPAction();

} // namespace CecHelper
