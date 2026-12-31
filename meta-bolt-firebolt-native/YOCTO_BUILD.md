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

# Building the firebolt-native bolt package with Yocto

Step by step, from a local project checkout to a `.bolt` package on a device. Commands run on the Yocto build host unless stated otherwise.

## 1. Prerequisites

- A Linux build host with the Yocto (kirkstone) build requirements, as listed in [meta-bolt-distro](https://github.com/rdkcentral/meta-bolt-distro/blob/develop/README.md#setup-and-building).
- `git` and the Google `repo` tool on `PATH`.
- A device reachable with `ssh <remote>` without a password prompt (needed by `bolt push` and `bolt run`).

## 2. Use the project checkout

The examples assume the complete project is checked out at
`~/tdk-firebolt-native-tests`. Keep `Source/`, `skeleton/` and `CMakeLists.txt`
next to the layer, because the recipe reads them from there.

```bash
cd ~/tdk-firebolt-native-tests/meta-bolt-firebolt-native
```

The layer root must not contain a `.repo` or `bolt/` directory from an earlier attempt. Remove them if they do:

```bash
rm -rf .repo bolt
```

## Quick start: one script

`build-bolt.sh` runs the whole procedure. It checks each prerequisite first (host tools, `repo`, git identity, layer files, network, disk, distro checkout, `bitbake`, `bolt`, recipes, base package) and stops with a fix hint at the first failure:

```bash
cd ~/tdk-firebolt-native-tests/meta-bolt-firebolt-native
export MIDDLEWARE_VERSION=9.0.1.0_community
export BASE_BOLT_VERSION=0.5.0
./build-bolt.sh --base           # first time: also builds the base package
./build-bolt.sh --install-repo   # also downloads the repo tool if missing
./build-bolt.sh --clean          # after changing the app or entry script
./build-bolt.sh --devshell       # edit the unpacked sources in a screen shell, then build on exit
./build-bolt.sh --clean --push <remote>
```

It builds with `bolt make firebolt-native --install --force-install`, then extracts the package and prints its config and the entry-script markers. The sections below explain each step.

The recipe preflight checks both targets with a single `bitbake-layers show-recipes` invocation, avoiding two redundant metadata parses. It still validates the current metadata on every run.

## 3. Set up the build environment

```bash
source ./setup-environment
```

- Fetches `meta-bolt-distro` into `deps/bolt` (tag set in `manifests/deps.xml`, written by `build-bolt.sh` from `BASE_BOLT_VERSION`) and creates `build/`.
- Use `source`, not `./`, so `bitbake` is on `PATH` in your shell.
- `repo` may print "unparseable HEAD" warnings; they are harmless as long as `deps/bolt/setup-environment` exists afterwards.
- A new shell needs `source ./setup-environment` again.

Check:

```bash
ls deps/bolt/setup-environment
command -v bitbake
```

## 4. Build the bolt tool (only if `bolt` is missing)

```bash
cd ~/tdk-firebolt-native-tests/meta-bolt-firebolt-native/build
command -v bolt || bitbake bolt-env
```

## 5. Create the local package store and build the base package

`bolt make` resolves `com.rdkcentral.base` from a directory named `bolts` that it finds by searching upward from the build directory. Bolt never creates it.

```bash
mkdir -p ~/bolts
cd ~/tdk-firebolt-native-tests/meta-bolt-firebolt-native/build
bolt make ../deps/bolt/package-configs/base.bolt.json --install
ls ~/bolts            # expect com.rdkcentral.base+0.5.0.bolt
```

`bolt make base` does not work from here: the tool only searches upward from the layer root, and `base.bolt.json` is under `deps/bolt/package-configs/`, so pass the file path.

The base version comes from the git tag of the distro checkout. If it is not the version in `package-configs/com.rdkcentral.fireboltnative.json`, change the dependency to match.

## 6. Build the app package

The recipe fetches only the Firebolt client/transport headers for a
middleware release at build time. Both versions must be set explicitly:

```bash
export MIDDLEWARE_VERSION=9.0.1.0_community
export BASE_BOLT_VERSION=0.5.0     # com.rdkcentral.base version and meta-bolt-distro tag
export BB_ENV_PASSTHROUGH_ADDITIONS="${BB_ENV_PASSTHROUGH_ADDITIONS:-} MIDDLEWARE_VERSION BASE_BOLT_VERSION"
```

```bash
cd ~/tdk-firebolt-native-tests/meta-bolt-firebolt-native/build
bolt make firebolt-native --install
ls com.rdkcentral.fireboltnative+*.bolt ~/bolts
```

- Runs `bitbake firebolt-native-bolt-image`, then packs the OCI image with `package-configs/com.rdkcentral.fireboltnative.json`.
- The `.bolt` is written to the directory you ran the command from. `--install` also copies it into `~/bolts`.
- Version `auto` resolves from the git tag or release branch of the layer, or `0.0.1` when the layer is not a git repository.

To build only the OCI image (no `.bolt`), or only the app:

```bash
bitbake firebolt-native-bolt-image     # image: tmp-glibc/deploy/images/arm/
bitbake firebolt-native-test           # just the app recipe
```

## 7. Push and run on the device

```bash
bolt push <remote> com.rdkcentral.base+0.5.0
bolt push <remote> com.rdkcentral.fireboltnative+*
bolt run  <remote> com.rdkcentral.fireboltnative+*
```

`bolt run` launches through the device's middleware when it is installed, otherwise directly with `crun`. A direct run is not started by the platform, so it gets no Firebolt session.

The entry point prints `FIREBOLT_ENDPOINT=<url>` first, then reads
`modules=...` and `tests=...` from `/data/module.config`. `modules=all`
selects `--all` and ignores tests. Specific modules select `--module=...`;
specific tests additionally select `--test=...`, while `tests=all` adds no
test filter. Absent selections default to `all`. The service always passes
`--config /data/platform.yaml`.

The device launcher prepares these files before launching:

```sh
./execute-firebolt-native.sh --module=Device,VideoOutput --test=uid,resolution --config Video.yaml
```

It writes `/opt/module.config` and copies the selected YAML into the app's
storageManager directory as `platform.yaml`.

| Variable | Default | Purpose |
|---|---|---|
| `FIREBOLT_NATIVE_LOG` | `/data/firebolt-native-execution.log` | File that receives the test output |

`<not set>` after `FIREBOLT_ENDPOINT=` means the platform did not inject a session, and the tests cannot connect.

## 8. Troubleshooting

| Symptom | Cause and fix |
|---|---|
| `bitbake: command not found` | The environment is not sourced. Run `source ./setup-environment` in this shell. |
| `deps/bolt/setup-environment` missing, `bolt/` appears at the layer root | An older `.repo` at the layer root made `repo` reuse it. `rm -rf .repo bolt deps`, then source again. |
| `Required com.rdkcentral.base+<ver>.bolt package not found` | `~/bolts` is missing the base package. See step 5. |
| `Could not find base.bolt.json` | Pass the path: `bolt make ../deps/bolt/package-configs/base.bolt.json --install`. |
| CMake: target `FireboltTransport::FireboltTransport` not found | The recipe's CMakeLists must `find_package(FireboltTransport)` before `FireboltClient`. This layer already does. |
| `do_rootfs`: sstate manifest for `firebolt-native:package_write_ipk` not found, arch `x86_64` | A recipe name ending in `-native` is treated as a host tool. The recipe is named `firebolt-native-test` for this reason. Do not rename it back. |
| Device: `Package metadata mismatch: requested ... but package contains ...` | The id or version asked for does not match the file. Push and run with the exact id `com.rdkcentral.fireboltnative`. |

## 9. Changing versions

- Base package: edit `refs/tags/<tag>` in `manifests/deps.xml` and the `com.rdkcentral.base` entry in `package-configs/com.rdkcentral.fireboltnative.json`, then `rm -rf .repo deps`, source the environment again and rebuild the base package (step 5).
- Test sources: bundled in `../Source/` next to this layer; `../CMakeLists.txt` and `../skeleton/` (the link-only Firebolt skeleton) are also read from there, so keep the whole `tdk-firebolt-native-tests/` folder together.
- Base package: `export BASE_BOLT_VERSION=<com.rdkcentral.base version>` (for example `0.5.0`; mandatory). It is written into `package-configs/com.rdkcentral.fireboltnative.json` and the `meta-bolt-distro` tag in `manifests/deps.xml`.
- Middleware release: `export MIDDLEWARE_VERSION=<middleware-manifest-rdke tag>` (for example `9.0.1.0_community`; mandatory). The Firebolt client/transport header versions are derived from it at build time by `files/resolve-platform-headers.py`; nothing is pinned in the recipe. Needs network access and `python3`.
- Missing/empty versions, invalid tag syntax, or tags absent from the respective
  upstream repository stop the build with an error. Network/access failures and
  lookup timeouts are errors too. There are no interactive prompts or defaults.
  The build wrapper validates before any build-side changes; the recipe checks
  again before header resolution/configuration for direct BitBake builds.
- SONAME of the device's Firebolt client library: `FIREBOLT_SONAME` in the recipe; verify it with `readelf -d` on the device.
