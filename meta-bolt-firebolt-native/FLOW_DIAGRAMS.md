<!--
##########################################################################
If not stated otherwise in this file or this component's Licenses.txt
file the following copyright and licenses apply:

Copyright 2026 RDK Management

Licensed under the Apache License, Version 2.0 (the "License");
you may not use this file except in compliance with the License.
You may obtain a copy of the License at

http://www.apache.org/licenses/LICENSE-2.0

Unless required by applicable law or agreed to in writing, software
distributed under the License is distributed on an "AS IS" BASIS,
WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
See the License for the specific language governing permissions and
limitations under the License.
##########################################################################
-->

# Firebolt Native – Execution Flow Diagrams

## App execution in its own container

The platform launches the Bolt app and injects `FIREBOLT_ENDPOINT` for the app's own session. Tests exercise that session.

```mermaid
flowchart TD
    A["execute-firebolt-native.sh (project root)<br/>install .bolt, copy platform.yaml + module.config<br/>to discovered app storage directory"] --> B["AppManager.launchApp<br/>com.rdkcentral.fireboltnative"]
    B --> C["Dobby starts container<br/>/data = device-specific app storage directory"]
    C --> D["Platform injects FIREBOLT_ENDPOINT<br/>ws://127.0.0.1:3473/?session=ID (host loopback)"]
    D --> E["firebolt-native-service (entryPoint)"]
    E --> F{"Endpoint is loopback?"}
    F -- yes --> G["Rewrite host to container default-route gateway<br/>(fallback 100.64.11.1)"]
    F -- no --> H
    G --> H["Read /data/platform.yaml and /data/module.config"]
    H --> I["firebolt-native --module=X | --all --config /data/platform.yaml"]
    I --> J["firebolt_backend: resolveEndpoint()<br/>uses FIREBOLT_ENDPOINT"]
    J --> K["Firebolt C++ client Connect(wsUrl)"]
    K -->|"gateway:port"| L["Dobby bridge forwards to host 127.0.0.1:port"]
    L --> M["Firebolt endpoint (this app's own session)"]
    I --> N["GTest workers (crash-isolated)<br/>call Firebolt APIs, validate results"]
    N <--> K
    N --> P["/data/firebolt-native-execution.log"]
    P --> Q["Host reads log from storageManager dir<br/>(script tail -f, saves /opt/firebolt-native-output.log)"]
```

