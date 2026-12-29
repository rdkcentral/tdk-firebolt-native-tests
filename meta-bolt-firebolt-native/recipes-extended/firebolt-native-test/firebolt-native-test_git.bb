##########################################################################
# If not stated otherwise in this file or this component's Licenses.txt
# file the following copyright and licenses apply:
#
# Copyright 2026 RDK Management
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
##########################################################################

SUMMARY = "Firebolt native API test app for RDK-E"
DESCRIPTION = "GoogleTest-based runner that exercises the Firebolt C++ client against the session the platform gives the app"
SECTION = "apps"

# The recipe must not be named "firebolt-native": a name ending in "-native"
# makes Yocto treat it as a build-host tool, and the image then cannot find
# its target package.

LICENSE = "Apache-2.0"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/Apache-2.0;md5=89aea4e17d99a7cacdbeed46a0096b10"

PV = "0.1.0"

# The test sources are bundled next to this layer:
#   tdk-firebolt-native-tests/{meta-bolt-firebolt-native,Source,skeleton,CMakeLists.txt}
# so nothing is fetched for them. The Firebolt client and transport headers
# are fetched by do_resolve_platform_headers.
FILESEXTRAPATHS:prepend := "${THISDIR}/../../../:"
SRC_URI = "file://Source \
           file://skeleton \
           file://CMakeLists.txt \
           file://resolve-platform-headers.py \
           file://validate-build-versions.py \
           file://firebolt-native-service \
          "
# The file:// entries unpack side by side in WORKDIR, the same layout as
# tdk-firebolt-native-tests/, so its CMakeLists.txt is used as is.
S = "${WORKDIR}"

# Firebolt headers follow the selected middleware release; its build-only
# skeleton links against the SONAME of the real client supplied by the device.
DEPENDS = " \
    googletest \
    nlohmann-json \
"

inherit cmake

# Export MIDDLEWARE_VERSION and BASE_BOLT_VERSION before BitBake and pass both
# through BB_ENV_PASSTHROUGH_ADDITIONS, or set both in local.conf.
FIREBOLT_HEADERS = "${WORKDIR}/platform-headers/firebolt"

python do_validate_build_versions() {
    import os
    import subprocess
    import sys

    environment = dict(os.environ)
    for name in ("MIDDLEWARE_VERSION", "BASE_BOLT_VERSION"):
        environment[name] = d.getVar(name) or ""
    try:
        subprocess.run(
            [sys.executable, os.path.join(d.getVar("WORKDIR"), "validate-build-versions.py")],
            env=environment, check=True,
        )
    except (OSError, subprocess.CalledProcessError) as exc:
        bb.fatal("Release version validation failed; build stopped: %s" % exc)
}
do_validate_build_versions[network] = "1"
do_validate_build_versions[vardeps] += "MIDDLEWARE_VERSION BASE_BOLT_VERSION"
addtask validate_build_versions after do_unpack before do_resolve_platform_headers do_configure

do_resolve_platform_headers() {
    if [ -z "${MIDDLEWARE_VERSION}" ]; then
        bbfatal "MIDDLEWARE_VERSION is required. Set both MIDDLEWARE_VERSION and BASE_BOLT_VERSION in local.conf or pass both through BB_ENV_PASSTHROUGH_ADDITIONS."
    fi
    python3 ${WORKDIR}/resolve-platform-headers.py \
        --middleware-version "${MIDDLEWARE_VERSION}" \
        --firebolt-out ${FIREBOLT_HEADERS} \
        --work ${WORKDIR}/platform-headers-work \
        --cache ${DL_DIR}/platform-headers \
        || bbfatal "could not fetch the platform headers for ${MIDDLEWARE_VERSION}"
}
do_resolve_platform_headers[network] = "1"
do_resolve_platform_headers[vardeps] += "MIDDLEWARE_VERSION"
addtask resolve_platform_headers after do_unpack before do_configure

# The real libFireboltClient comes from the device. FIREBOLT_SONAME must match
# it exactly (readelf -d /usr/lib/libFireboltClient.so* on the device).
FIREBOLT_SONAME ?= "libFireboltClient.so.0"

# libFireboltClient is provided by the device, not by a package in this build,
# so the shared-library RDEPENDS check
# cannot find a provider.
INSANE_SKIP:${PN} += "file-rdeps"

EXTRA_OECMAKE += " \
    -DFIREBOLT_CLIENT_INC=${FIREBOLT_HEADERS}/client/include \
    -DFIREBOLT_TRANSPORT_INC=${FIREBOLT_HEADERS}/transport/include \
    -DFIREBOLT_SONAME=${FIREBOLT_SONAME} \
"

do_install:append() {
    install -d ${D}${bindir}
    install -m 0755 ${WORKDIR}/firebolt-native-service ${D}${bindir}/firebolt-native-service
}

FILES:${PN} += "${bindir}/firebolt-native-service"
