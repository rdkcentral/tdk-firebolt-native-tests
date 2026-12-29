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

# tdk-firebolt-native-tests

`firebolt-native` is a GoogleTest-based runner that exercises the **Firebolt C++ client** (`firebolt-cpp-client`) on an RDK-E device. It is packaged as a Bolt app, `com.rdkcentral.fireboltnative`, built with Yocto, and run on the device through AppManager. The platform gives the app a session-specific `FIREBOLT_ENDPOINT`, and the tests call the real Firebolt APIs through it.

## What is in this repository

| Path | Purpose |
|---|---|
| `Source/include`, `Source/src` | The tests: one `.cpp`/`.h` pair per Firebolt module (Accessibility, Actions, Advertising, Device, Discovery, Display, Lifecycle2, Localization, Metrics, Network, Presentation, SpeechSynthesis, Stats, TextToSpeech, VideoOutput, VideoOutput_Functional), the generic test framework (`apitest.cpp`, `test_framework.h`, `test_log.h`, `test_config`) and the Firebolt backend (`firebolt_backend.cpp`). |
| `CMakeLists.txt` | The top-level build. It compiles every `Source/src/*.cpp` into the single `firebolt-native` binary. |
| `skeleton/` | Link-only skeleton libraries (see below). Only skeleton libraries live here, not real implementations. |
| `meta-bolt-firebolt-native/` | The Yocto layer: recipe, Bolt package config, image recipe, `build-bolt.sh`, and the detailed docs. |
| [execute-firebolt-native.sh](./execute-firebolt-native.sh) | Device-side package installer, test launcher, and report generator. Not used for Yocto compilation. |
| `meta-bolt-firebolt-native/.../files/` | `resolve-platform-headers.py` (fetches headers at build time) and `firebolt-native-service` (the app's entry script). |

Keep all of these folders together: the recipe reads `Source/`, `skeleton/` and `CMakeLists.txt` from next to the layer.

## How it compiles

The app is built by the Yocto recipe `firebolt-native-test`. Nothing is built from the real platform libraries. The binary is compiled against **headers** and linked against **skeleton libraries**, and the device provides the real libraries at runtime.

1. **Version selection.** You set `MIDDLEWARE_VERSION` (an RDK-E `middleware-manifest-rdke` tag, e.g. `9.0.1.0_community`). Every header version is derived from it. Nothing is pinned in the recipe.

   ```bash
   export MIDDLEWARE_VERSION=9.0.1.0_community
   ```

2. **Header fetch** (recipe task `do_resolve_platform_headers`, script `resolve-platform-headers.py`):
   - Clones `middleware-manifest-rdke` at that tag and reads `rdke-middleware.xml`.
   - The `middleware-generic` submanifest leads to `meta-rdk-video`, whose `firebolt-cpp-client` and `firebolt-cpp-transport` recipes give the Firebolt versions.
   - Only the headers are extracted (tarball sha256 is checked and downloads are cached in `${DL_DIR}/platform-headers`).
3. **Skeleton library.** `skeleton/src/` holds a build-only libFireboltClient skeleton. It uses the device's SONAME, so the linked binary records the right `DT_NEEDED` entry. The skeleton library is not installed into the package.
4. **Build.** CMake compiles all sources into `firebolt-native`. `build-bolt.sh` then runs `bolt make`, which packages the binary, `firebolt-native-service` and the package config into `com.rdkcentral.fireboltnative.bolt`.

```mermaid
flowchart TD
    A["export MIDDLEWARE_VERSION=9.0.1.0_community<br/>export BASE_BOLT_VERSION=0.5.0"] --> B["./build-bolt.sh"]
    B --> C["Checks: host tools, layer files, network, disk"]
    C --> D["repo init + repo sync<br/>fetch meta-bolt-distro, poky, bitbake"]
    D --> E["setup-environment<br/>creates build/ with local.conf and bblayers.conf"]
    E --> F["bitbake bolt-env<br/>builds the bolt tool (not installed on a fresh host)"]
    F --> G{"base package<br/>com.rdkcentral.base"}
    G -- "default" --> H["bolt make base<br/>builds the real base package (long)"]
    G -- "--placeholder-base" --> H2["bolt make: empty base package<br/>(real base comes from the device)"]
    H --> I["Base installed in ~/bolts<br/>(needed by bolt make to resolve the dependency)"]
    H2 --> I
    I --> I2["bitbake firebolt-native-test"]

    subgraph recipe ["Recipe firebolt-native-test"]
        direction TB
        I2 --> J["do_resolve_platform_headers<br/>runs resolve-platform-headers.py<br/>(network access, MIDDLEWARE_VERSION passed in)"]
        J --> J1["Clone middleware-manifest-rdke at tag MIDDLEWARE_VERSION<br/>parse rdke-middleware.xml"]

        subgraph fb ["Firebolt headers"]
            direction TB
            J1 --> B1["Read submanifest middleware-generic<br/>(revision tag)"]
            B1 --> B2["Clone rdke-middleware-generic-manifest<br/>parse middleware-generic.xml"]
            B2 --> B3["Read meta-rdk-video tag, clone it"]
            B3 --> B4["recipes-extended/firebolt-cpp-client and firebolt-cpp-transport<br/>read PV, release tarball URL, sha256"]
            B4 --> B5["Download release tarballs, verify sha256<br/>extract include/ of client and transport"]
        end

        B5 --> H2["platform-headers/firebolt"]
        H2 --> K["do_configure: CMake<br/>-DFIREBOLT_CLIENT_INC, -DFIREBOLT_TRANSPORT_INC<br/>links Firebolt skeleton"]
        K --> L["do_compile: firebolt-native"]
        L --> M["do_install: /usr/bin/firebolt-native,<br/>firebolt-native-service"]
    end

    M --> N["bitbake firebolt-native-bolt-image<br/>(OCI image)"]
    N --> O["bolt make firebolt-native"]
    O --> P["Verify package contents"]
    P --> Q["com.rdkcentral.fireboltnative.bolt"]
```

The recipe's `FIREBOLT_SONAME` must match the device exactly. Check it with `readelf -d <library>` on the device.

## Build workflow (Yocto)

With the project checked out locally:

```bash
cd tdk-firebolt-native-tests/meta-bolt-firebolt-native
export MIDDLEWARE_VERSION=9.0.1.0_community
export BASE_BOLT_VERSION=0.5.0
./build-bolt.sh
```

Both variables are mandatory: missing, empty, malformed, or nonexistent release
tags cause an error and immediate exit, without prompting or using defaults.
The middleware tag must exist in `rdkcentral/middleware-manifest-rdke`; the base
tag must exist in `rdkcentral/meta-bolt-distro`. Network/access errors and tag
lookup timeouts also stop the build. Validation runs before installing tools,
changing package metadata, or starting a checkout/build. The recipe validates
both versions too when called directly through BitBake.

`BASE_BOLT_VERSION` is the `com.rdkcentral.base` version the app depends on. It is also the `meta-bolt-distro` tag the base package is built from. The script writes it into `package-configs/com.rdkcentral.fireboltnative.json` and `manifests/deps.xml`, and fetches `deps/` again if it was made for another version. Optional flags:

```bash
./build-bolt.sh --install-repo   # download Google's "repo" tool if it is not installed
./build-bolt.sh --base           # force a rebuild of the base package
./build-bolt.sh --placeholder-base  # skip building the base package (see below)
./build-bolt.sh --clean          # after changing sources or the entry script
./build-bolt.sh --devshell       # edit the unpacked sources, then build on exit
```

Test progress and summaries are printed to the console and captured in the
execution log. Only Firebolt client and transport headers are fetched.

The script checks every prerequisite (host tools, `repo`, git identity, layer files, network, disk, distro checkout, bitbake, bolt, recipes, base package) and stops with a fix hint at the first failure. The base package `com.rdkcentral.base` is built into `~/bolts` automatically when missing. `--install-repo` downloads Google's `repo` tool if it is missing. The `.bolt` is written to `meta-bolt-firebolt-native/build/` by default.

Requirements: a Yocto build host as described in [meta-bolt-distro](https://github.com/rdkcentral/meta-bolt-distro), `python3`, and network access to GitHub and the release source archives.

Yocto is the supported build path. BitBake manages GoogleTest, nlohmann-json,
and the native Bolt packaging tools.

### Building without the base package

The app declares `com.rdkcentral.base` as a dependency, and `bolt make` needs a base `.bolt` to resolve it. By default, when the matching package is not in `~/bolts`, the script creates an empty `com.rdkcentral.base` with the required version. The device must provide the real base package at runtime. Use `--no-placeholder-base` to make a missing real base package an error. The placeholder is build-time only.

## Day-to-day development

1. Edit or add a module under `Source/` (a `.cpp` in `Source/src/`, a header in `Source/include/`). Every `Source/src/*.cpp` is picked up automatically.
2. Rebuild with `./build-bolt.sh --clean`.
3. Install and run on the device (below).

## Running on the device

**A YAML configuration file is mandatory.** Copy the `.bolt`,
[execute-firebolt-native.sh](./execute-firebolt-native.sh), and your YAML file
(for example, `Video.yaml`) into `/opt` on the device. Run the script on the
device and **pass the copied YAML file using `--config <path>`**.
The path must refer to the file on the device, not on your build host.

The script installs the package, launches the app through AppManager, captures
the output and produces a report:

```sh
cd /opt
./execute-firebolt-native.sh --config /opt/Video.yaml --report=html
./execute-firebolt-native.sh --config /opt/Video.yaml --module=Device,VideoOutput --test=uid,resolution
```

The launcher defaults to all modules and tests when module/test options are
omitted. It writes `/opt/module.config`, copies it into
the app's discovered storageManager directory, and copies the selected YAML
there as `platform.yaml` before launching. No pre-created selection file is
needed. Without module/test options, the launcher generates:

```ini
modules=all
tests=all
```

The service reads these keys from `/data/module.config`. `modules=all` runs
the binary with `--all`, ignoring `tests`. With specific modules, `tests=all`
passes only `--module=...`; otherwise both `--module=...` and `--test=...`
are passed. The service always adds `--config /data/platform.yaml`.

Output is saved on the device as `/opt/firebolt-native-output.log` (plus `.html` / `.csv`). The HTML report has a Device Details block (version, IP, total execution time) and a per-module summary.

To run a subset, the binary accepts `--module=Device,VideoOutput` and a config file (`--config /data/platform.yaml`); without `--module` it shows an interactive module menu. Each module prints one block per API with its checks (`[PASS]`, `[FAIL]`, `[INFO]`) and a `MODULE` tag, so reports can group the results.

## License

See [LICENSE](./LICENSE), matching the supplied tdk-video license. Metadata
defaults to MIT unless otherwise stated; other files use their explicit
license or default to Apache-2.0. Recipe source licensing follows the
associated recipe.

## Further reading

All inside [meta-bolt-firebolt-native/](meta-bolt-firebolt-native):

- `README.md`: layer layout and build overview.
- `YOCTO_BUILD.md`: step-by-step build and troubleshooting.
- `RUNTIME_GUIDE.md`: test harness structure, the Bolt app and Firebolt endpoint, viewing console/log output, lifecycle notes.
