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
 */

#ifndef FIREBOLTCLIENT_EXPORT_H
#define FIREBOLTCLIENT_EXPORT_H

#define FIREBOLTCLIENT_EXPORT __attribute__((visibility("default")))
#define FIREBOLTCLIENT_NO_EXPORT __attribute__((visibility("hidden")))
#define FIREBOLTCLIENT_DEPRECATED __attribute__((__deprecated__))
#define FIREBOLTCLIENT_DEPRECATED_EXPORT FIREBOLTCLIENT_EXPORT FIREBOLTCLIENT_DEPRECATED
#define FIREBOLTCLIENT_DEPRECATED_NO_EXPORT FIREBOLTCLIENT_NO_EXPORT FIREBOLTCLIENT_DEPRECATED

#endif
