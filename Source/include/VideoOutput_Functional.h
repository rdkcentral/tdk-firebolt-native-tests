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

#include "test_framework.h"

#include "firebolt/firebolt.h"

// VideoOutput_Functional module fixture — VideoOutput API tests that change the
// device state through Thunder (DisplaySettings resolution, HdmiCecSource) and
// then check what the Firebolt API and its events report.
APITEST_FIXTURE(VideoOutput_Functional)
{
protected:
    Firebolt::VideoOutput::IVideoOutput& api()
    {
        return Firebolt::IFireboltAccessor::Instance().VideoOutputInterface();
    }
};
