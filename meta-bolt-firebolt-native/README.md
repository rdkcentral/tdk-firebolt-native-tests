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

# meta-bolt-firebolt-native

This layer is shipped inside `tdk-firebolt-native-tests/`, next to `Source/`; keep that folder structure, because the recipe reads `../Source`, `../skeleton` and `../CMakeLists.txt`.

A bitbake meta layer that builds the **firebolt-native** test app as a Firebolt **bolt** package, `com.rdkcentral.fireboltnative`.

The app tests the Firebolt C++ client library on a device. The package declares
the `urn:rdk:permission:firebolt` permission, and the platform injects a
session-specific `FIREBOLT_ENDPOINT`, which `firebolt-native` reads directly.
The endpoint and client connection were verified on the device.

## Layout

```
conf/                       layer.conf and conf-notes
manifests/deps.xml          repo manifest for meta-bolt-distro (pinned to a tag)
package-configs/            bolt package metadata
recipes-core/images/        firebolt-native-bolt-image
recipes-extended/firebolt-native-test/
    firebolt-native-test_git.bb  builds the bundled ../Source/
                                 (builds /usr/bin/firebolt-native)
    files/firebolt-native-service   package entry point
    files/resolve-platform-headers.py  fetches the headers at build time
setup-environment, repo-sync        Yocto build environment setup
```

Next to this layer (in `tdk-firebolt-native-tests/`): `Source/` (tests),
`CMakeLists.txt` (CMake build; Source/ has none) and `skeleton/` (the link-only
Firebolt skeleton). The recipe uses that `CMakeLists.txt`
unchanged (the folders unpack side by side in `WORKDIR`). Builds are supported
through Yocto only: BitBake builds GoogleTest, nlohmann-json, and the native
packaging tools.

## Build

Build-host prerequisites are those of [meta-bolt-distro](https://github.com/rdkcentral/meta-bolt-distro/blob/develop/README.md#setup-and-building).

Easiest: clone `tdk-firebolt-native-tests`, then

```
cd tdk-firebolt-native-tests/meta-bolt-firebolt-native
export MIDDLEWARE_VERSION=9.0.1.0_community
export BASE_BOLT_VERSION=0.5.0
./build-bolt.sh --base --install-repo          # first run; later runs: ./build-bolt.sh
```

`build-bolt.sh` installs `repo` (with `--install-repo`), sets up bitbake, builds `bolt` if missing and runs `bolt make`. Manual steps:

```
cd meta-bolt-firebolt-native
export MIDDLEWARE_VERSION=9.0.1.0_community
export BASE_BOLT_VERSION=0.5.0
export BB_ENV_PASSTHROUGH_ADDITIONS="${BB_ENV_PASSTHROUGH_ADDITIONS:-} MIDDLEWARE_VERSION BASE_BOLT_VERSION"
source setup-environment
bitbake bolt-env                 # only if the bolt tool is not installed
bolt make firebolt-native
```

Both version variables must be explicitly supplied. The build script and recipe
reject missing/empty values, malformed tags, nonexistent tags, and failed or
timed-out tag lookups; there are no prompts or version defaults.
`MIDDLEWARE_VERSION` must be a tag in `rdkcentral/middleware-manifest-rdke`, and
`BASE_BOLT_VERSION` must be a tag in `rdkcentral/meta-bolt-distro`.
For direct BitBake builds, pass both variables through as above or set both in
`conf/local.conf`. Keep the distro checkout and package-config base dependency
aligned with the selected base version; `build-bolt.sh` does this automatically.

The base package `com.rdkcentral.base` (version in `package-configs/com.rdkcentral.fireboltnative.json`) must be in the local package store first (`bolt fetch`, or build it as described in meta-bolt-distro).

The test sources are bundled in `../Source/` (`include/`, `src/`), so no test repository is fetched; edit them there and rebuild. It does not build `firebolt-cpp-client`: it fetches the client and transport public headers (versions read from meta-rdk-video of the chosen `MIDDLEWARE_VERSION`, e.g. 0.7.1 and 1.1.13 for 9.0.1.0_community), links a build-only skeleton library `libFireboltClient` with the device SONAME (`FIREBOLT_SONAME`, default `libFireboltClient.so.0`; check with `readelf -d` on the device) and uses the real library on the device at runtime. It depends on `googletest` and `nlohmann-json`.

The recipe task `do_resolve_platform_headers` (`files/resolve-platform-headers.py`)
clones `middleware-manifest-rdke` at `MIDDLEWARE_VERSION`, follows the
`middleware-generic` submanifest to `meta-rdk-video`, and reads the Firebolt
client/transport recipes for release versions, archive URLs and sha256 checksums.
It extracts only their headers. Archives are cached in
`${DL_DIR}/platform-headers`. The build needs network access and `python3` on
the build host. Test progress and results are written to the console and
execution log.

Full step-by-step instructions, including troubleshooting: [YOCTO_BUILD.md](YOCTO_BUILD.md).

Image only: `bitbake firebolt-native-bolt-image`.

## Run on a device

```
bolt push <remote> com.rdkcentral.base+<version>
bolt push <remote> com.rdkcentral.fireboltnative+*
bolt run  <remote> com.rdkcentral.fireboltnative+*
```

For device-side installation, copy [execute-firebolt-native.sh](../execute-firebolt-native.sh)
from the project root (it is not needed for Yocto compilation),
exactly one `com.rdkcentral.fireboltnative+<version>.bolt`, and a YAML configuration
onto the device, then run the script as root:

```sh
/opt/execute-firebolt-native.sh --module=Device,VideoOutput --test=uid,resolution --config Video.yaml
```

It defaults to all modules and tests and reads `/opt/platform.yaml` unless
`--config <path>` (or `--config=<path>`) is supplied. It generates
`/opt/module.config` from the selections. It checks the installed version and
skips installation if it matches, discovers
the app's storageManager mount, copies the config files there, launches the app
without `launchArgs`, and
streams the log directly from the discovered storageManager directory, saving
the complete output to `/opt/firebolt-native-output.log`.

The entry point `/usr/bin/firebolt-native-service` reads `/data/platform.yaml`
and passes it to the runner. It reads `modules` and `tests` keys from
`/data/module.config`, each defaulting to `all` if absent:

```ini
modules=Device,VideoOutput
tests=uid,resolution
```

`modules=all` passes `--all` and ignores the test selection. With specific
modules, `tests=all` passes only `--module=...`; specific tests add
`--test=...`. These files
are in the app's writable storage and are not baked into the Bolt package.

| Variable | Default | Purpose |
|---|---|---|
| `FIREBOLT_NATIVE_LOG` | `/data/firebolt-native-execution.log` | File that receives the test output |

For a manual launch without the installer script, place `platform.yaml` and
optional `module.config` in this app's persistent storage directory on the
device. Its host path varies by device; the container sees it as `/data`.
The launcher discovers this directory from process mount tables and prints
the resolved path, so no fixed host storage path needs to be configured.

## Check the session

1. Run the package and read the first output line. If it prints `FIREBOLT_ENDPOINT=<not set>`, the platform did not inject a session, and the app fails at its connect step.
2. While the app is loaded (it is held by default), `org.rdk.AppManager.getLoadedApps` on `127.0.0.1:9998` should list `com.rdkcentral.fireboltnative` with an `appInstanceId`. The gtest runner's own discovery uses that id.
