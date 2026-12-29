#!/bin/bash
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

# Builds the com.rdkcentral.fireboltnative bolt package (see YOCTO_BUILD.md).
# Every prerequisite is checked before it is needed; the script stops at the
# first one that fails and says how to fix it.
#
#   ./build-bolt.sh [--clean] [--devshell] [--base] [--placeholder-base] [--push <remote>] [--out <dir>] [--install-repo]
#
#   --clean         cleansstate the app recipe first (forces a fresh build)
#   --devshell      open a devshell (in screen) on the unpacked app sources so you
#                   can edit them; the build continues when you type exit
#                   (cannot be combined with --clean, which deletes the sources)
#   --base          build and install the base package into ~/bolts first
#   --push <remote> push the base and app packages to <remote> with bolt push
#   --out <dir>     where the .bolt is written (default: <layer>/build)
#   --placeholder-base  use an empty com.rdkcentral.base instead of building the real one
#                   (the app still depends on base; the device supplies the real one)
#   --install-repo  download the Google "repo" tool into ~/bin when it is missing
#
# Versions: MIDDLEWARE_VERSION (header sources) and BASE_BOLT_VERSION
# (com.rdkcentral.base and its meta-bolt-distro tag) must be exported explicitly.
#
# Run it with bash from anywhere; do not source it.

set -uo pipefail

LAYER_DIR=$(readlink -m "$(dirname "${BASH_SOURCE[0]}")")
CLEAN=0
DEVSHELL=0
BUILD_BASE=0
PLACEHOLDER_BASE=0
INSTALL_REPO=0
REMOTE=""
OUT_DIR="${LAYER_DIR}/build"
BOLT_STORE="${BOLT_STORE:-${HOME}/bolts}"
APP_CONFIG="${LAYER_DIR}/package-configs/com.rdkcentral.fireboltnative.json"
MIN_FREE_GB=30

while [ $# -gt 0 ]; do
    case "$1" in
        --clean) CLEAN=1 ;;
        --devshell) DEVSHELL=1 ;;
        --base) BUILD_BASE=1 ;;
        --placeholder-base) PLACEHOLDER_BASE=1 ;;
        --install-repo) INSTALL_REPO=1 ;;
        --push) REMOTE="${2:?--push needs a remote}"; shift ;;
        --out) OUT_DIR="${2:?--out needs a directory}"; shift ;;
        -h|--help) sed -n '/^# Builds /,/^# Run it/{ /^# Run it/d; p; }' "$0"; exit 0 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done

[ "${DEVSHELL}" = 1 ] && [ "${CLEAN}" = 1 ] && {
    echo "--devshell and --clean cannot be combined: --clean deletes the sources you would edit" >&2
    exit 2
}

STEP=0
step() { STEP=$((STEP + 1)); echo; echo "==> [${STEP}] $*"; }
ok()   { echo "    OK    $*"; }
info() { echo "    ..    $*"; }
die()  { echo "    FAIL  $1" >&2; shift; for l in "$@"; do echo "          $l" >&2; done; exit 1; }

# run <description> <command...>: runs a command and stops on failure
run() {
    local what="$1"; shift
    info "${what}"
    "$@" || die "${what} failed" "command: $*"
}

cd "${LAYER_DIR}" || die "cannot enter ${LAYER_DIR}"

# -------------------------------------------------------- required versions
step "Validating required release versions"
python3 "${LAYER_DIR}/recipes-extended/firebolt-native-test/files/validate-build-versions.py" \
    || die "release version validation failed; no build was started"
export MIDDLEWARE_VERSION BASE_BOLT_VERSION
BASE_VERSION="${BASE_BOLT_VERSION}"
export BB_ENV_PASSTHROUGH_ADDITIONS="${BB_ENV_PASSTHROUGH_ADDITIONS:-} MIDDLEWARE_VERSION BASE_BOLT_VERSION"

# ---------------------------------------------------------------- host tools
step "Checking host tools"
for tool in git python3 curl awk sed make gcc; do
    if command -v "${tool}" >/dev/null 2>&1; then
        ok "${tool}: $(command -v "${tool}")"
    else
        die "${tool} is not installed" "install it with your package manager and run again"
    fi
done

if command -v repo >/dev/null 2>&1; then
    ok "repo: $(command -v repo)"
elif [ "${INSTALL_REPO}" = 1 ]; then
    info "repo not found, downloading it to ${HOME}/bin/repo"
    mkdir -p "${HOME}/bin"
    curl -fsSL https://storage.googleapis.com/git-repo-downloads/repo -o "${HOME}/bin/repo" \
        || die "could not download repo"
    chmod +x "${HOME}/bin/repo"
    export PATH="${HOME}/bin:${PATH}"
    command -v repo >/dev/null 2>&1 || die "repo still not on PATH after install"
    ok "repo installed: $(command -v repo)"
else
    die "repo is not installed (command -v repo returned nothing)" \
        "run this script again with --install-repo, or install it yourself:" \
        "  mkdir -p ~/bin && curl https://storage.googleapis.com/git-repo-downloads/repo > ~/bin/repo" \
        "  chmod +x ~/bin/repo && export PATH=~/bin:\$PATH"
fi

git config user.name >/dev/null 2>&1 && git config user.email >/dev/null 2>&1 \
    || die "git user.name / user.email are not set (repo needs them)" \
           "  git config --global user.name \"Your Name\"" \
           "  git config --global user.email you@example.com"
ok "git identity: $(git config user.name) <$(git config user.email)>"

# ------------------------------------------------------------ layer contents
step "Checking the layer files"
for f in setup-environment repo-sync manifests/deps.xml conf/layer.conf \
         package-configs/firebolt-native.bolt.json package-configs/com.rdkcentral.fireboltnative.json \
         recipes-core/images/firebolt-native-bolt-image.bb \
         recipes-extended/firebolt-native-test/firebolt-native-test_git.bb \
         ../CMakeLists.txt \
         ../skeleton/src/firebolt_client_skeleton.cpp \
         recipes-extended/firebolt-native-test/files/validate-build-versions.py \
         recipes-extended/firebolt-native-test/files/resolve-platform-headers.py \
         recipes-extended/firebolt-native-test/files/firebolt-native-service; do
    [ -f "${LAYER_DIR}/${f}" ] && ok "${f}" || die "missing layer file: ${f}"
done
[ -f "${LAYER_DIR}/../Source/src/main.cpp" ] \
    && ok "bundled sources (../Source)" \
    || die "missing ../Source/src/main.cpp" "keep meta-bolt-firebolt-native and Source together in one folder"

ok "middleware version: ${MIDDLEWARE_VERSION}"
python3 -m json.tool "${APP_CONFIG}" >/dev/null || die "invalid JSON: ${APP_CONFIG}"
ok "package config is valid JSON"
sh -n "${LAYER_DIR}/recipes-extended/firebolt-native-test/files/firebolt-native-service" \
    || die "entry script has a syntax error"
ok "entry script syntax"

# The com.rdkcentral.base version the app depends on, and the meta-bolt-distro
# tag the base package is built from, both follow BASE_BOLT_VERSION.
CURRENT_BASE=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["dependencies"]["com.rdkcentral.base"])' "${APP_CONFIG}") \
    || die "cannot read the base dependency from ${APP_CONFIG}"
ok "base package version: ${BASE_VERSION}"

DEPS_XML="${LAYER_DIR}/manifests/deps.xml"
if [ "${CURRENT_BASE}" != "${BASE_VERSION}" ]; then
    sed -i "s#\(\"com.rdkcentral.base\": *\"\)[^\"]*\"#\1${BASE_VERSION}\"#" "${APP_CONFIG}"
    info "package config now depends on com.rdkcentral.base ${BASE_VERSION} (was ${CURRENT_BASE})"
fi
sed -i "s#\(name=\"meta-bolt-distro\"[^>]*revision=\"refs/tags/\)[^\"]*\"#\1${BASE_VERSION}\"#" "${DEPS_XML}"
python3 -m json.tool "${APP_CONFIG}" >/dev/null || die "invalid JSON after updating ${APP_CONFIG}"
[ "$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["dependencies"]["com.rdkcentral.base"])' "${APP_CONFIG}")" = "${BASE_VERSION}" ] \
    || die "could not set the base dependency in ${APP_CONFIG}"
grep -q "refs/tags/${BASE_VERSION}\"" "${DEPS_XML}" || die "could not set the distro tag in ${DEPS_XML}"
ok "distro tag in deps.xml: ${BASE_VERSION}"

# A checkout made for another version has to be fetched again.
if [ -d "${LAYER_DIR}/deps/bolt/.git" ] || [ -f "${LAYER_DIR}/deps/bolt/.git" ]; then
    CHECKED_OUT=$(git -C "${LAYER_DIR}/deps/bolt" describe --tags --exact-match 2>/dev/null || true)
    if [ "${CHECKED_OUT}" != "${BASE_VERSION}" ]; then
        info "deps/bolt is at '${CHECKED_OUT:-unknown}', not ${BASE_VERSION}; fetching it again"
        rm -rf "${LAYER_DIR}/deps"
    fi
fi

# ------------------------------------------------------------ network, disk
step "Checking network and disk"
# Use git itself: a plain HEAD request to github.com can be rejected by a proxy
# even though git operations (which repo and bitbake use) work.
if timeout 30 git ls-remote --exit-code https://github.com/rdkcentral/meta-bolt-distro HEAD >/dev/null 2>&1 \
    || curl -sS --max-time 15 -o /dev/null https://github.com 2>/dev/null; then
    ok "github.com reachable"
else
    die "github.com is not reachable" "repo and bitbake fetch sources from GitHub; check proxy or network settings"
fi
FREE_GB=$(df -Pk "${LAYER_DIR}" 2>/dev/null | awk 'NR == 2 { print int($4 / 1048576) }')
if [ -n "${FREE_GB}" ] && [ "${FREE_GB}" -lt "${MIN_FREE_GB}" ]; then
    die "only ${FREE_GB} GB free in ${LAYER_DIR}; a Yocto build needs about ${MIN_FREE_GB} GB or more"
fi
ok "free disk: ${FREE_GB:-unknown} GB"

# --------------------------------------------------- meta-bolt-distro checkout
step "Checking the meta-bolt-distro checkout"
if [ -f "${LAYER_DIR}/deps/bolt/setup-environment" ]; then
    ok "deps/bolt present"
else
    info "deps/bolt is missing, fetching it with repo"
    # a stale .repo at the layer root makes repo check the distro out to ./bolt
    if [ -d "${LAYER_DIR}/.repo" ] && [ ! -d "${LAYER_DIR}/deps/.repo" ]; then
        info "removing stale ${LAYER_DIR}/.repo and ${LAYER_DIR}/bolt"
        rm -rf "${LAYER_DIR}/.repo" "${LAYER_DIR}/bolt"
    fi
fi

# -------------------------------------------------------- build environment
step "Setting up the build environment"
# oe-init-build-env reads unset variables and returns non-zero in normal cases,
# so strict mode is off while it runs. setup-environment runs repo-sync if needed.
set +u
# shellcheck disable=SC1091
source ./setup-environment
setup_status=$?
set -u
[ "${setup_status}" -eq 0 ] || die "setup-environment failed (exit ${setup_status})" \
    "check the repo output above; section 2 of YOCTO_BUILD.md covers stale .repo problems"
[ -f "${LAYER_DIR}/deps/bolt/setup-environment" ] || die "deps/bolt/setup-environment still missing after repo sync"
ok "deps/bolt present"
command -v bitbake >/dev/null 2>&1 || die "bitbake is not on PATH after setup-environment"
ok "bitbake: $(command -v bitbake)"
[ -d "${LAYER_DIR}/build/conf" ] || die "build/conf was not created"
ok "build directory: ${LAYER_DIR}/build"
grep -q "meta-bolt-firebolt-native" "${LAYER_DIR}/build/conf/bblayers.conf" \
    && ok "layer is in bblayers.conf" \
    || die "meta-bolt-firebolt-native is not in build/conf/bblayers.conf" \
           "run: bitbake-layers add-layer ${LAYER_DIR}"
set -e

# ------------------------------------------------------------------ bolt tool
step "Checking the bolt tool"
# The build environment can put a placeholder named "bolt" on PATH that only
# prints "The 'bolt' tool was not found"; so check that bolt actually runs.
bolt_works() {
    command -v bolt >/dev/null 2>&1 || return 1
    local out
    out=$(bolt --help 2>&1 </dev/null) || true
    case "${out}" in *"tool was not found"*|"") return 1 ;; esac
    return 0
}

if bolt_works; then
    ok "bolt: $(command -v bolt)"
else
    info "bolt not found or not usable, building bolt-env"
    bitbake bolt-env || die "bitbake bolt-env failed"
    hash -r
    # bolt-env leaves the tool in its recipe sysroot; put it on PATH directly
    # instead of relying on the environment to pick it up.
    BOLT_BIN=$(ls -t "${LAYER_DIR}"/build/tmp*/work/bolt-linux/bolt-env/*/recipe-sysroot-native/usr/bin/bolt 2>/dev/null | head -n 1)
    if [ -n "${BOLT_BIN}" ]; then
        info "using ${BOLT_BIN}"
        PATH="$(dirname "${BOLT_BIN}"):${PATH}"
        export PATH
        hash -r
    fi
    bolt_works || die "bolt is still not usable after bolt-env (PATH: $(command -v bolt || echo none); output: $(bolt --help 2>&1 </dev/null | head -n 2))" \
        "open a new shell, run: source ./setup-environment, then run this script again"
    ok "bolt: $(command -v bolt)"
fi

# --------------------------------------------------------- recipes and image
step "Checking the recipes"
bitbake -p >/dev/null 2>&1 || die "bitbake could not parse the recipes" "run 'bitbake -p' to see the error"
ok "recipes parse"
bitbake -e firebolt-native-test >/dev/null 2>&1 \
    || die "recipe firebolt-native-test not found by bitbake" \
           "run: bitbake -e firebolt-native-test"
ok "firebolt-native-test found"
bitbake -e firebolt-native-bolt-image >/dev/null 2>&1 \
    || die "image recipe firebolt-native-bolt-image not found" \
           "run: bitbake -e firebolt-native-bolt-image"
ok "firebolt-native-bolt-image found"

# ------------------------------------------------------------- local package store
step "Checking the local package store (${BOLT_STORE})"
mkdir -p "${BOLT_STORE}"
case "${BOLT_STORE}" in
    "${LAYER_DIR}"/*|"$(dirname "${LAYER_DIR}")"/bolts|"${HOME}"/bolts) ok "store location is on bolt's search path" ;;
    *) info "WARNING: bolt looks for 'bolts' above the build directory; ${BOLT_STORE} may not be found" ;;
esac

find_base() { ls "${BOLT_STORE}"/com.rdkcentral.base+"${BASE_VERSION}"*.bolt 2>/dev/null | head -n 1; }

if [ "${PLACEHOLDER_BASE}" = 1 ] && [ "${BUILD_BASE}" = 0 ] && [ -z "$(find_base)" ]; then
    info "--placeholder-base given, creating an empty com.rdkcentral.base ${BASE_VERSION}"
    PH_USED=1
    PH_DIR=$(mktemp -d)
    printf '{"id":"com.rdkcentral.base","version":"%s","name":"base (placeholder)","packageType":"base","entryPoint":"/","configuration":{}}\n' "${BASE_VERSION}" \
        > "${PH_DIR}/com.rdkcentral.base.json"
    printf '{"config":"com.rdkcentral.base.json","direct":{"empty":true}}\n' > "${PH_DIR}/base.bolt.json"
    ( cd "${LAYER_DIR}/build" && bolt make "${PH_DIR}/base.bolt.json" --install --force-install ) \
        || { rm -rf "${PH_DIR}"; die "creating the placeholder base package failed"; }
    rm -rf "${PH_DIR}"
elif [ "${BUILD_BASE}" = 1 ] || [ -z "$(find_base)" ]; then
    [ "${BUILD_BASE}" = 1 ] && info "--base given, building the base package" \
        || info "com.rdkcentral.base ${BASE_VERSION} is not in the store, building it"
    ( cd "${LAYER_DIR}/build" && bolt make "${LAYER_DIR}/deps/bolt/package-configs/base.bolt.json" --install --force-install ) \
        || die "building the base package failed"
fi
BASE_BOLT=$(find_base)
[ -n "${BASE_BOLT}" ] || die "com.rdkcentral.base ${BASE_VERSION} is still not in ${BOLT_STORE}" \
    "the built base version comes from the distro git tag; make it match the dependency in ${APP_CONFIG}"
ok "base package: ${BASE_BOLT}"

# ------------------------------------------------------------------ app build
if [ "${CLEAN}" = 1 ]; then
    step "Cleaning firebolt-native-test"
    run "bitbake -c cleansstate firebolt-native-test" bitbake -c cleansstate firebolt-native-test
fi

if [ "${DEVSHELL}" = 1 ]; then
    step "Opening a devshell on firebolt-native-test"
    command -v screen >/dev/null 2>&1 \
        || die "screen is not installed" "install it (for example: sudo apt install screen) and run again"
    [ -t 0 ] && [ -t 1 ] || die "--devshell needs an interactive terminal"
    # Let bitbake open the devshell in screen instead of guessing a terminal.
    export OE_TERMINAL=screen
    export BB_ENV_PASSTHROUGH_ADDITIONS="${BB_ENV_PASSTHROUGH_ADDITIONS:-} OE_TERMINAL"
    info "the shell starts in WORKDIR (tests are in Source/)"
    info "edit what you need, then type 'exit' to leave and continue the build"
    run "bitbake -c devshell firebolt-native-test" bitbake -c devshell firebolt-native-test
    # Re-running do_install after do_package trips pseudo ("path mismatch"):
    # the packaging output hard-links source files recorded in pseudo's
    # database. Drop that stale state; the sources (git/) are left alone.
    WORKDIR_PATH=$(bitbake -e firebolt-native-test 2>/dev/null | sed -n 's/^WORKDIR="\(.*\)"$/\1/p')
    case "${WORKDIR_PATH}" in
        */work/*/firebolt-native-test/*)
            info "removing stale pseudo/package state in ${WORKDIR_PATH}"
            rm -rf "${WORKDIR_PATH}/pseudo" "${WORKDIR_PATH}/package" \
                   "${WORKDIR_PATH}/packages-split" "${WORKDIR_PATH}/image" \
                   "${WORKDIR_PATH}/sstate-build-package" "${WORKDIR_PATH}/sstate-build-package_qa"
            ;;
        *) die "could not determine WORKDIR of firebolt-native-test" ;;
    esac
    # Edits in the work directory do not change the task signature, so force
    # the compile (and what follows) to run again.
    run "recompiling with your edits" bitbake -f -c compile firebolt-native-test
    run "packaging the recipe" bitbake firebolt-native-test
fi

step "Building the app package"
mkdir -p "${OUT_DIR}" || die "cannot create ${OUT_DIR}"
cd "${OUT_DIR}" || die "cannot enter ${OUT_DIR}"
run "bolt make firebolt-native --install --force-install" bolt make firebolt-native --install --force-install

APP_BOLT=$(ls -t "${OUT_DIR}"/com.rdkcentral.fireboltnative+*.bolt 2>/dev/null | head -n 1)
[ -n "${APP_BOLT}" ] || die "no com.rdkcentral.fireboltnative+*.bolt in ${OUT_DIR} after bolt make"
ok "package: ${APP_BOLT} ($(du -h "${APP_BOLT}" | cut -f1))"

# --------------------------------------------------------------- verification
step "Verifying the package contents"
CHECK_PARENT=$(mktemp -d)
CHECK_DIR="${CHECK_PARENT}/extract"   # bolt extract needs a directory that does not exist yet
trap 'rm -rf "${CHECK_PARENT}"' EXIT
run "extracting the package" bolt extract "${APP_BOLT}" --out="${CHECK_DIR}" \
    --rootfs="${CHECK_DIR}/rootfs" --package-config="${CHECK_DIR}/config.json"
python3 -m json.tool "${CHECK_DIR}/config.json" || die "extracted package config is not valid JSON"

ENTRY=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["entryPoint"])' "${CHECK_DIR}/config.json")
PKG_BASE=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["dependencies"]["com.rdkcentral.base"])' "${CHECK_DIR}/config.json")
[ "${PKG_BASE}" = "${BASE_VERSION}" ] && ok "package depends on base ${PKG_BASE}" \
    || die "package depends on base ${PKG_BASE}, expected ${BASE_VERSION}"

ROOT="${CHECK_DIR}/rootfs"
[ -f "${ROOT}${ENTRY}" ] && ok "entry point ${ENTRY} present" || die "entry point ${ENTRY} missing from the package"
[ -x "${ROOT}${ENTRY}" ] && ok "entry point is executable" || die "entry point ${ENTRY} is not executable"
[ -x "${ROOT}/usr/bin/firebolt-native" ] && ok "/usr/bin/firebolt-native present" \
    || die "/usr/bin/firebolt-native missing from the package"
for marker in 'FIREBOLT_NATIVE_LOG' 'gateway_ip()'; do
    grep -qF "${marker}" "${ROOT}${ENTRY}" && ok "entry script has: ${marker}" \
        || die "entry script is missing '${marker}'; the package has an old script" \
               "rebuild with --clean"
done
if file "${ROOT}/usr/bin/firebolt-native" 2>/dev/null | grep -q 'ARM'; then
    ok "firebolt-native is an ARM binary"
else
    info "could not confirm the binary architecture (the 'file' tool may be missing)"
fi

# ------------------------------------------------------------------------ push
if [ -n "${REMOTE}" ]; then
    step "Pushing to ${REMOTE}"
    ssh -o BatchMode=yes -o ConnectTimeout=10 "${REMOTE}" true 2>/dev/null \
        || die "cannot ssh to ${REMOTE} without a password prompt" "bolt push needs non-interactive ssh access"
    ok "ssh to ${REMOTE}"
    [ "${PLACEHOLDER_BASE}" = 1 ] && [ -n "${PH_USED:-}" ] \
        || run "pushing the base package" bolt push "${REMOTE}" "${BASE_BOLT}"
    run "pushing the app package" bolt push "${REMOTE}" "${APP_BOLT}"
fi

step "Done"
echo "    package: ${APP_BOLT}"
echo "    store:   ${BOLT_STORE}"
echo "    base:    ${BASE_BOLT}"
