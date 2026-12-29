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

# Firebolt Native Device Testing: Concepts and Runtime Guide

This guide explains how to configure, build, and run
`com.rdkcentral.fireboltnative` and collect its test output.

Related documentation:

- [Project README](../README.md)
- [Bolt layer README](./README.md)
- [Yocto build guide](./YOCTO_BUILD.md)
- [App entry-point script](./recipes-extended/firebolt-native-test/files/firebolt-native-service)

## 1. Native apps, web apps, and testing

### What is a native app?

A native app runs compiled code for the device's operating system and CPU.
`firebolt-native` is a native C++ executable using GoogleTest and the
Firebolt C++ client. It runs inside a Bolt/Dobby container, but it does not
need a browser or a web page to execute its API tests.

### What is a web app?

A web app runs HTML, CSS, and JavaScript inside a browser engine such as
WPE WebKit. It may still be packaged and launched by the platform as an app;
"web app" describes its application runtime, not whether it is launched by
AppManager.

### Native testing versus web testing

| Aspect | Native testing | Web testing |
|---|---|---|
| Test runtime | Compiled native process, such as a C++ GoogleTest binary | Browser/WebKit runtime, usually JavaScript |
| Typical target | Native client libraries, services, C++ API behavior | Web API bindings, browser behavior, DOM/UI and JavaScript integration |
| Typical tooling | GoogleTest, native debugger, device logs | Browser automation, JavaScript test runner, Web Inspector |
| Shared platform dependencies | App launch, permissions, service availability, app session | App launch, permissions, service availability, app session |

Both kinds of app can use platform services. A native test checks the native
client path; a web test checks the browser/JavaScript path. Neither category
automatically tests the other path.

```text
Native test:
GoogleTest case -> Firebolt C++ client -> Firebolt endpoint -> platform service

Web test:
JavaScript test -> browser Firebolt binding -> Firebolt endpoint -> platform service
```

## 2. Test harness structure

The harness separates generic GoogleTest orchestration from Firebolt-specific
connection setup:

| Path | Responsibility |
|---|---|
| `src/main.cpp` | Registers available test modules |
| `src/apitest.cpp` | Generic CLI, module/test selection, menu, lifecycle orchestration, workers |
| `include/test_framework.h` | Generic test macros, module registry, and backend contract |
| `include/test_log.h` | Formatted checks, test output, and summaries |
| `src/firebolt_backend.cpp` | Firebolt endpoint connection and disconnection |
| `include/<Module>.h`, `src/<Module>.cpp` | Fixture and tests for each API module |

The runner starts with a sanity connection (`initialize()` then `terminate()`).
If that succeeds, it runs selected tests in worker processes. A worker connects
to Firebolt, runs its tests, and disconnects. The sanity test's `TERMINATE`
means disconnecting the Firebolt client; it is **not** the same as asking
AppManager to terminate the app/container.

Module selection is supported by the native runner itself:

```sh
./firebolt-native --module=Device
./firebolt-native --module=Device,VideoOutput
./firebolt-native --module=VideoOutput_Functional --test=resolution
./firebolt-native --all
```

`--module` and `--test` accept comma-separated names. Module names are
validated by the runner.

API coverage requested during this work included Crypto operations such as
key generation/import, encryption/decryption, signing/verification, key
management, and session-key derivation; and TextToSpeech calls/events such as
`speak`, `pause`, `resume`, `cancel`, voice listing, and speech lifecycle/error
events.

## 3. Bolt app and Firebolt endpoint

The platform launches the Bolt app through AppManager. The app entry point is
`/usr/bin/firebolt-native-service`, which runs `/usr/bin/firebolt-native`.
AppManager supplies a session-specific `FIREBOLT_ENDPOINT`; its session ID
matches the app's `appInstanceId`.

### Why a native app needs `FIREBOLT_ENDPOINT`

`firebolt-cpp-client` is a client library, not the implementation of the
device's Firebolt services. Its API methods provide a C++ interface, but calls
such as `Device.uid()` need to reach the platform service that owns the actual
device data. The client uses `FIREBOLT_ENDPOINT` to find that service and
communicate with it.

The session component of the endpoint associates requests with this app
instance and its platform permissions. Without a usable endpoint and session,
the client cannot make the remote API request; initialization or API calls
will fail. Web apps have the same need for a route to the platform service,
although their JavaScript client library hides some connection details.

```text
Native test -> Firebolt C++ client -> WebSocket endpoint + app session
            -> platform Firebolt service -> response to the test
```

```text
AppManager.launchApp
        |
        v
Bolt entry point: firebolt-native-service
        |
        +--> FIREBOLT_ENDPOINT=<session URL>
        |
        v
firebolt-native -> Firebolt C++ client -> WPEFramework endpoint
```

### Why the endpoint is rewritten

The device's WPEFramework listener is on host loopback (`127.0.0.1:3473`).
The app runs in a separate network namespace, where `127.0.0.1` refers to the
container itself. Dobby forwards traffic from the container gateway to the
host listener. The service script therefore rewrites a
loopback endpoint to use the container-reachable gateway.

```text
Host namespace                         App container namespace
WPEFramework
127.0.0.1:3473  <--- Dobby forwarding ---  100.64.11.1:3473
                                            ^
                                            |
                                      app at 100.64.11.x
```

## 4. Viewing test output

The [device execution script](../execute-firebolt-native.sh) generates an HTML
report by default (`--report=html|csv|both|no`). Its Device Details section shows
the IPv4 address selected by the device's route to `1.1.1.1` (no packets are sent),
an always-visible Version field from `/version.txt`, and total execution time.
For HTML reports, timing starts immediately after the launch request completes.
The installer polls `org.rdk.AppManager.getLoadedApps` at one-second intervals
(each request has a five-second timeout), first observing
`com.rdkcentral.fireboltnative` and then waiting for it to disappear.
This measures app lifetime, including the wrapper's post-test delay, not just
API-test runtime. The installer waits at most 120 seconds after log capture for
disappearance; RPC errors, an unobserved app, or a timeout are shown as
Unavailable with a warning. CSV-only and no-report runs do not wait for this
lifecycle measurement.

The HTML report supports manual Jira IDs, Issue Type, and Remarks. Use Save
to keep edits in the browser's localStorage. The Jira filter lists the entered
IDs and a No Jira option. The report does not contact Jira or require a PAT
or Python helper.

The service writes runner output to `/data/firebolt-native-execution.log` inside
the app container. The host path backing `/data` varies by device. The launcher
discovers the app's persistent storage directory from process mount tables and
prints it in the `Copied runtime config files to ...` message.

To read the log directly on the host, set `APP_DATA_DIR` to that printed path:

```sh
APP_DATA_DIR='<discovered-app-data-directory>'
cat "$APP_DATA_DIR/firebolt-native-execution.log"
tail -f "$APP_DATA_DIR/firebolt-native-execution.log"
```

No fixed host storage path is required. The launcher reads the log
directly from the discovered directory and saves a copy at
`/opt/firebolt-native-output.log`.

## 5. Runtime module selection

The service does not consume AppManager `launchArgs`. Select modules and tests
with the device launcher:

```sh
./execute-firebolt-native.sh --module=Device,VideoOutput --test=uid,resolution --config Video.yaml
```

The launcher writes `/opt/module.config` and copies it into the app's
persistent storage directory before launching:

```text
<discovered-app-data-directory>/module.config
```

Its format is:

```ini
modules=Device,VideoOutput
tests=uid,resolution
```

The host directory is discovered automatically; it is not a fixed path across
devices. The container sees this directory as `/data`. The service passes
`--module=Device,VideoOutput --test=uid,resolution` for this example.
`modules=all` runs all modules (`--all`), regardless of `tests`.
With specific modules and `tests=all`, only `--module=...` is passed.
Missing keys, or an absent/empty file, default to `all`. Malformed entries
are errors; the file is parsed as data, not executed.

The launcher also copies the file supplied with `--config` into the same
directory as `platform.yaml`. The service always adds
`--config /data/platform.yaml`. Without launcher options, it selects all
modules and tests and copies `/opt/platform.yaml`.

## 6. App lifecycle

After the runner exits, the service prints the execution log, waits 30 seconds
to allow log collection, and exits with the runner's status.

## 7. Yocto/Bolt build notes

The Yocto layer build script is `meta-bolt-firebolt-native/build-bolt.sh`.
Run it from the layer root, not from a separate `build/` directory:

```sh
cd tdk-firebolt-native-tests/meta-bolt-firebolt-native
export MIDDLEWARE_VERSION=9.0.1.0_community   # header versions derive from it
export BASE_BOLT_VERSION=0.5.0              # base package and meta-bolt-distro tag
./build-bolt.sh --help
./build-bolt.sh --clean
```

Both version variables are mandatory for building. Missing or invalid versions
stop the build before any build work starts.

The app links against a build-only Firebolt client skeleton; the device supplies
the real library at runtime, so its SONAME must match (see YOCTO_BUILD.md,
section 9).

The script checks prerequisites such as `repo`, the layer files, distro tag,
free disk space, BitBake environment, recipes, and the Bolt package store.
