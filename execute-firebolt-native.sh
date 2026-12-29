#!/bin/sh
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

# Device-side installation, execution, and reporting; not part of the Yocto build.

set -u

usage() {
    echo "Usage: $0 [--module=Device,VideoOutput] [--test=uid,resolution] [--config Video.yaml] [--report=html|csv|both|no]"
    echo "Defaults: --module=all --test=all --config /opt/platform.yaml --report=html"
}

fail() {
    echo "ERROR: $*" >&2
    exit 1
}

REPORT=html
MODULES=all
TESTS=all
YAML_FILE=/opt/platform.yaml
while [ "$#" -gt 0 ]; do
    case "$1" in
        --report=html|--report=csv|--report=both|--report=no) REPORT=${1#--report=} ;;
        --module=*) MODULES=${1#--module=} ;;
        --test=*) TESTS=${1#--test=} ;;
        --config)
            [ "$#" -ge 2 ] || fail "--config requires a file path"
            YAML_FILE=$2
            shift
            ;;
        --config=*) YAML_FILE=${1#--config=} ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "ERROR: unknown option: $1" >&2
            usage >&2
            exit 2
            ;;
    esac
    shift
done

case "$MODULES" in
    ''|,*|*,|*,,*|*[!A-Za-z0-9_,.-]*) fail "invalid --module selection: $MODULES" ;;
esac
case "$TESTS" in
    ''|,*|*,|*,,*|*[!A-Za-z0-9_,.-]*) fail "invalid --test selection: $TESTS" ;;
esac
[ -n "$YAML_FILE" ] || fail "--config requires a file path"
[ -f "$YAML_FILE" ] && [ -r "$YAML_FILE" ] || fail "missing or unreadable config file: $YAML_FILE"

APP_ID=com.rdkcentral.fireboltnative
RPC_URL=${APPMANAGER_URL:-http://127.0.0.1:9998/jsonrpc}
CAPTURE_FILE=/opt/firebolt-native-output.log
CSV_FILE=/opt/firebolt-native-output.csv
HTML_FILE=/opt/firebolt-native-output.html
DATA_TMP=/tmp/firebolt-native-rows.$$.js
TIMING_TMP=/tmp/firebolt-native-timing.$$
MONITOR_PID=
TAIL_PID=

cleanup() {
    if [ -n "$MONITOR_PID" ]; then
        kill "$MONITOR_PID" 2>/dev/null || true
        wait "$MONITOR_PID" 2>/dev/null || true
    fi
    if [ -n "$TAIL_PID" ]; then
        kill "$TAIL_PID" 2>/dev/null || true
        wait "$TAIL_PID" 2>/dev/null || true
    fi
    rm -f "$DATA_TMP" "$TIMING_TMP"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

for command in curl awk cat chmod cp grep mkdir pgrep sed sleep tr; do
    command -v "$command" >/dev/null 2>&1 || fail "required command not found: $command"
done

monitor_app() {
    seen=0
    attempts=0
    while :; do
        reply=$(curl -fsS --max-time 5 -H 'content-type:text/plain;' \
            --data-binary '{"jsonrpc":2.0,"id":10,"method":"org.rdk.AppManager.getLoadedApps"}' "$RPC_URL") || {
            echo "Unavailable: getLoadedApps request failed" > "$TIMING_TMP"
            return
        }
        if printf '%s' "$reply" | grep -Eq '"error"[[:space:]]*:' ||
            ! printf '%s' "$reply" | grep -Eq '"result"[[:space:]]*:[[:space:]]*\['; then
            echo "Unavailable: invalid getLoadedApps response" > "$TIMING_TMP"
            return
        fi
        if printf '%s' "$reply" | grep -Eq '"appId"[[:space:]]*:[[:space:]]*"com[.]rdkcentral[.]fireboltnative"'; then
            seen=1
        elif [ "$seen" = 1 ]; then
            awk -v start="$LAUNCH_UPTIME" \
                '{ printf "%.1f seconds\n", $1 - start }' \
                /proc/uptime > "$TIMING_TMP"
            return
        else
            attempts=$((attempts + 1))
            if [ "$attempts" -ge 60 ]; then
                echo "Unavailable: app was not observed in getLoadedApps" > "$TIMING_TMP"
                return
            fi
        fi
        sleep 1
    done
}

set -- /opt/"${APP_ID}"+*.bolt
if [ "$#" -ne 1 ] || [ ! -f "$1" ]; then
    fail "expected exactly one /opt/${APP_ID}+*.bolt package"
fi
BOLT_FILE=$1
PACKAGE_NAME=${BOLT_FILE##*/}
VERSION=${PACKAGE_NAME#"${APP_ID}"+}
VERSION=${VERSION%.bolt}
case "$VERSION" in
    ''|*[!A-Za-z0-9._-]*) fail "cannot determine a valid package version from ${PACKAGE_NAME}" ;;
esac

MODULE_FILE=/opt/module.config
printf 'modules=%s\ntests=%s\n' "$MODULES" "$TESTS" > "$MODULE_FILE" \
    || fail "could not write $MODULE_FILE"
chmod 0644 "$MODULE_FILE" || fail "could not set module.config permissions to 0644"

INSTALLED_PAYLOAD='{"jsonrpc":2.0,"id":6,"method":"org.rdk.AppManager.getInstalledApps"}'
INSTALLED_REPLY=$(curl -fsS -H 'content-type:text/plain;' --data-binary "$INSTALLED_PAYLOAD" "$RPC_URL") \
    || fail "could not query installed apps"
printf '%s' "$INSTALLED_REPLY" | grep -Eq '"error"[[:space:]]*:' \
    && fail "getInstalledApps returned an RPC error"
APP_RECORD=$(printf '%s\n' "$INSTALLED_REPLY" |
    sed 's/}[[:space:]]*,[[:space:]]*{/}\n{/g' |
    grep -E '"appId"[[:space:]]*:[[:space:]]*"com[.]rdkcentral[.]fireboltnative"' || true)
INSTALLED_VERSION=$(printf '%s\n' "$APP_RECORD" |
    sed -n 's/.*"versionString"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p')

if [ "$INSTALLED_VERSION" = "$VERSION" ]; then
    echo "$APP_ID version $VERSION is already installed; skipping install"
else
    [ -z "$INSTALLED_VERSION" ] || echo "Installed version $INSTALLED_VERSION differs; installing $VERSION"
    INSTALL_PAYLOAD=$(printf \
        '{"jsonrpc":2.0,"id":7,"method":"org.rdk.AppPackageManager.install","params":{"packageId":"%s","version":"%s","additionalMetadata":[{"name":"type","value":"native/dac-app"}],"fileLocator":"%s"}}' \
        "$APP_ID" "$VERSION" "$BOLT_FILE")
    echo "Installing $PACKAGE_NAME"
    INSTALL_REPLY=$(curl -fsS -H 'content-type:text/plain;' --data-binary "$INSTALL_PAYLOAD" "$RPC_URL") \
        || fail "package installation request failed"
    printf '%s\n' "$INSTALL_REPLY"
    printf '%s' "$INSTALL_REPLY" | grep -Eq '"error"[[:space:]]*:' \
        && fail "package installation returned an RPC error"
    printf '%s' "$INSTALL_REPLY" | grep -Eq '"result"[[:space:]]*:[[:space:]]*"NONE"' \
        || fail "package installation did not return result NONE"
fi

STORAGE_MANAGER_ROOT=$(
    cat /proc/[0-9]*/mountinfo 2>/dev/null |
        awk 'NR==FNR {
            if ($4 == "/" && !($3 in mountpoint)) mountpoint[$3] = $5
            next
        }
        $5 == "/data" && $4 ~ /\/storageManager\// {
            sub(/[^\/]*$/, "", $4)
            if (mountpoint[$3] != "") {
                print mountpoint[$3] $4
                exit
            }
        }' /proc/self/mountinfo -
)
[ -n "$STORAGE_MANAGER_ROOT" ] || fail "could not discover the device storageManager path from process mount tables"

APP_DATA_DIR="${STORAGE_MANAGER_ROOT}${APP_ID}"
mkdir -p "$APP_DATA_DIR" || fail "cannot create app storage directory: $APP_DATA_DIR"
cp "$YAML_FILE" "$APP_DATA_DIR/platform.yaml" || fail "could not copy $YAML_FILE to app storage as platform.yaml"
chmod 0644 "$APP_DATA_DIR/platform.yaml" || fail "could not set platform.yaml permissions to 0644"
cp "$MODULE_FILE" "$APP_DATA_DIR/module.config" || fail "could not copy module.config to app storage"
chmod 0644 "$APP_DATA_DIR/module.config" || fail "could not set module.config permissions to 0644"
echo "Copied runtime config files to $APP_DATA_DIR"

LAUNCH_PAYLOAD=$(printf \
    '{"jsonrpc":2.0,"id":9,"method":"org.rdk.AppManager.launchApp","params":{"appId":"%s","intent":""}}' \
    "$APP_ID")
echo "Launching $APP_ID"
LAUNCH_REPLY=$(curl -fsS -H 'content-type:text/plain;' --data-binary "$LAUNCH_PAYLOAD" "$RPC_URL") \
    || fail "app launch request failed"
LAUNCH_UPTIME=$(awk '{print $1}' /proc/uptime)
printf '%s\n' "$LAUNCH_REPLY"
printf '%s' "$LAUNCH_REPLY" | grep -Eq '"error"[[:space:]]*:' \
    && fail "app launch returned an RPC error"
printf '%s' "$LAUNCH_REPLY" | grep -Eq '"result"[[:space:]]*:[[:space:]]*null' \
    || fail "app launch did not return result null"

case "$REPORT" in
    html|both)
        monitor_app &
        MONITOR_PID=$!
        ;;
esac

WRAPPER_PID=
attempt=0
echo "Waiting for the firebolt-native-service wrapper"
while [ "$attempt" -lt 30 ] && [ -z "$WRAPPER_PID" ]; do
    PIDS=$(pgrep -f '/bin/sh /usr/bin/firebolt-native-service' 2>/dev/null || true)
    if [ -n "$PIDS" ]; then
        set -- $PIDS
        [ "$#" -eq 1 ] || fail "multiple firebolt-native-service wrappers found: $PIDS"
        WRAPPER_PID=$1
        break
    fi
    sleep 1
    attempt=$((attempt + 1))
done
[ -n "$WRAPPER_PID" ] || fail "could not find the launched firebolt-native-service wrapper"
echo "Found wrapper PID $WRAPPER_PID"

RUNNER_PID=
attempt=0
echo "Waiting for the firebolt-native runner process"
while [ "$attempt" -lt 60 ] && [ -z "$RUNNER_PID" ]; do
    for candidate in $(pgrep -P "$WRAPPER_PID" 2>/dev/null || true); do
        if [ -r "/proc/${candidate}/cmdline" ]; then
            command_line=$(tr '\000' ' ' < "/proc/${candidate}/cmdline")
            case "$command_line" in
                /usr/bin/firebolt-native\ *) RUNNER_PID=$candidate ;;
            esac
        fi
    done
    [ -n "$RUNNER_PID" ] && break
    sleep 1
    attempt=$((attempt + 1))
done
[ -n "$RUNNER_PID" ] || fail "could not find the firebolt-native runner process"

CONTAINER_LOG="${APP_DATA_DIR}/firebolt-native-execution.log"
attempt=0
while [ "$attempt" -lt 30 ] && [ ! -r "$CONTAINER_LOG" ]; do
    sleep 1
    attempt=$((attempt + 1))
done
[ -r "$CONTAINER_LOG" ] || fail "cannot read container log: $CONTAINER_LOG"

echo "Runner PID $RUNNER_PID; streaming output while tests run"
tail -n +1 -f "$CONTAINER_LOG" &
TAIL_PID=$!
while kill -0 "$RUNNER_PID" 2>/dev/null; do
    sleep 1
done

# The wrapper keeps the container alive for 60 seconds after the runner exits.
sleep 1
kill "$TAIL_PID" 2>/dev/null || true
wait "$TAIL_PID" 2>/dev/null || true
TAIL_PID=
cat "$CONTAINER_LOG" > "$CAPTURE_FILE" || fail "could not save output to $CAPTURE_FILE"

EXECUTION_TIME=
if [ -n "$MONITOR_PID" ]; then
    echo "Waiting for $APP_ID to disappear from getLoadedApps (up to 120 seconds)"
    attempt=0
    while kill -0 "$MONITOR_PID" 2>/dev/null && [ "$attempt" -lt 120 ]; do
        sleep 1
        attempt=$((attempt + 1))
    done
    if kill -0 "$MONITOR_PID" 2>/dev/null; then
        kill "$MONITOR_PID" 2>/dev/null || true
        wait "$MONITOR_PID" 2>/dev/null || true
        EXECUTION_TIME="Unavailable: app did not disappear within 120 seconds after tests"
    else
        wait "$MONITOR_PID" || true
        if [ -s "$TIMING_TMP" ]; then
            EXECUTION_TIME=$(cat "$TIMING_TMP")
        else
            EXECUTION_TIME="Unavailable: lifecycle monitor exited without a result"
        fi
    fi
    MONITOR_PID=
    case "$EXECUTION_TIME" in Unavailable:*) echo "WARNING: $EXECUTION_TIME" >&2 ;; esac
fi

if [ "$REPORT" = no ]; then
    echo
    echo "Complete output saved to $CAPTURE_FILE (no report requested)"
    exit 0
fi

# Same row layout as scripts/log_to_excel.py (S.No., API, Status, Log Data,
# Jira, Issue Type, Remarks), with a leading Module column replacing the
# per-module sheets. PASS/FAIL/SKIP map to SUCCESS/FAILURE/N/A.
CSV_OUT=/dev/null
case "$REPORT" in csv|both) CSV_OUT=$CSV_FILE ;; esac
awk -v dat="$DATA_TMP" '
function jq(s) { gsub(/\\/, "\\\\", s); gsub(/"/, "\\\"", s); gsub(/\n/, "\\n", s); gsub(/<\//, "<\\/", s); return "\"" s "\"" }
function q(s) { gsub(/"/, "\"\"", s); return "\"" s "\"" }
function flush(   st, m) {
    if (api == "") return
    # A "[INFO] MODULE <name>" line printed by the runner names the owner;
    # otherwise the last known module (or the first --module entry) is used.
    if (tag != "") module = tag
    st = (status == "PASS") ? "SUCCESS" : (status == "FAIL") ? "FAILURE" : "N/A"
    n[module]++
    print q(module) "," n[module] "," q(api) "," st "," q(details) ",,,"
    print "R(" jq(module) "," jq(api) "," jq(st) "," jq(details) ");" > dat
    api = ""; details = ""; tag = ""
}
BEGIN {
    module = "Unknown"
    print "Module,S.No.,API,Status,Log Data,Jira,Issue Type,Remarks"
}
{
    line = $0
    gsub(/\033\[[0-9;?]*[ -\/]*[@-~]/, "", line)
    gsub(/\r/, "", line)
    if (line ~ /✓ *Suite /) {
        flush()
        sub(/^.*✓ *Suite +/, "", line)
        sub(/[ │]+$/, "", line)
        module = line
        next
    }
    # " Command executing ... --module=A,B": the first module is the default
    if (line ~ /Command executing .*--module=/) {
        m = line
        sub(/^.*--module=/, "", m)
        sub(/[ ,].*$/, "", m)
        if (m != "") module = m
        next
    }
    # Module header, e.g. " Device  ›  Run all   ·   12 tests"
    if (line ~ /^ *[A-Za-z0-9_.-]+ +› .*[0-9]+ tests?$/) {
        flush()
        sub(/^ */, "", line)
        sub(/ +› .*$/, "", line)
        module = line
        next
    }
    if (line ~ /^ *\[ *[0-9]+ *\/ *[0-9]+\] +\[(PASS|FAIL|SKIP)\] +/) {
        flush()
        sub(/^ *\[ *[0-9]+ *\/ *[0-9]+\] +\[/, "", line)
        status = substr(line, 1, 4)
        sub(/^[A-Z]+\] +/, "", line)
        split(line, parts, " ")
        api = parts[1]
        next
    }
    if (api == "") next
    t = line
    gsub(/^[ \t]+|[ \t]+$/, "", t)
    if (length(t) >= 8 && t !~ /[A-Za-z0-9\[\]]/) { flush(); next }
    if (line ~ /^ *(├|└)/) {
        sub(/^ *(├|└)[─ ]*/, "", line)
        gsub(/^[ \t]+|[ \t]+$/, "", line)
        if (line ~ /^\[INFO\] +MODULE +/) {
            tag = line
            sub(/^\[INFO\] +MODULE +/, "", tag)
            next
        }
        details = (details == "") ? line : details "\n" line
    }
}
END { flush() }
' "$CAPTURE_FILE" > "$CSV_OUT" || fail "could not create report data"

echo
echo "Complete output saved to $CAPTURE_FILE"
case "$REPORT" in csv|both) echo "CSV report saved to $CSV_FILE" ;; esac

# Self-contained HTML dashboard with the same data as log_to_excel.py: summary
# table, per-module tabs, status/text filters, and editable Jira / Issue Type /
# Remarks cells (kept in the browser's localStorage).
[ -f "$DATA_TMP" ] || : > "$DATA_TMP"
if [ "$REPORT" = csv ]; then
    rm -f "$DATA_TMP"
    exit 0
fi
DEVICE_IP=
if command -v ip >/dev/null 2>&1; then
    DEVICE_IP=$(ip -4 route get 1.1.1.1 2>/dev/null |
        awk '{for (i=1; i<NF; i++) if ($i == "src") {print $(i+1); exit}}')
fi
if [ -z "$DEVICE_IP" ]; then
    DEVICE_IP="Unavailable: could not determine the device IPv4 address"
    echo "WARNING: $DEVICE_IP" >&2
fi
{
cat <<'EOT'
<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Firebolt Native Test Report</title>
<style>
:root{--bg:#fff;--card:#f3f3f3;--text:#3b3b3b;--muted:#717171;--line:#d4d4d4;--pass:#39720e;--fail:#a1260d;--na:#8c5900;--accent:#00778f;--orange:#a94e0a;--btn:#17617a;--th:#006e86}
/* RDK palette as used in rdk-test-agent-studio: cyan #00b3dc, orange #f58233, amber #fdb73b, green #91c848 */
@media(prefers-color-scheme:dark){:root{--bg:#1e1e1e;--card:#252526;--text:#cccccc;--muted:#9d9d9d;--line:#3c3c3c;--pass:#91c848;--fail:#f48771;--na:#fdb73b;--accent:#00b3dc;--orange:#f58233;--btn:#0e639c;--th:#9d9d9d}}
*{box-sizing:border-box}
body{margin:0;font:14px/1.45 system-ui,-apple-system,Segoe UI,Roboto,sans-serif;background:var(--bg);color:var(--text)}
header{padding:20px 28px;display:flex;justify-content:space-between;align-items:baseline;flex-wrap:wrap;gap:8px}
h1{margin:0;font-size:22px}.muted{color:var(--muted)}
main{padding:0 28px 40px;max-width:1400px;margin:auto}
.cards{display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:14px;margin-bottom:18px}
.card{background:var(--card);border:1px solid var(--line);border-radius:7px;padding:16px}
.card:first-child{border-left:4px solid var(--accent);background:color-mix(in srgb,var(--accent) 9%,var(--bg))}
.card .v{font-size:28px;font-weight:700}.card .l{color:var(--muted);font-size:12px;text-transform:uppercase;letter-spacing:.06em}
.SUCCESS-c{color:var(--pass)}.FAILURE-c{color:var(--fail)}.NA-c{color:var(--na)}
.panel{background:var(--card);border:1px solid var(--line);border-radius:7px;padding:16px;margin-bottom:18px;overflow-x:auto}
.panel h2{margin:0 0 12px;font-size:15px}
.bar{display:flex;height:10px;border-radius:6px;overflow:hidden;background:var(--line);min-width:120px}
.bar i{display:block;height:100%}.bar .p{background:var(--pass)}.bar .f{background:#ff3030}.bar .n{background:var(--na)}
table{border-collapse:collapse;width:100%}
th,td{text-align:left;padding:7px 10px;border-bottom:1px solid var(--line);vertical-align:top}
th{color:var(--th);font-size:12px;text-transform:uppercase;letter-spacing:.05em;white-space:nowrap}
td.st{white-space:nowrap}
.badge{display:inline-block;padding:2px 8px;border-radius:4px;font-size:11px;font-weight:600;border:1px solid var(--line)}
.badge.SUCCESS{color:var(--pass);border-color:var(--pass);background:color-mix(in srgb,var(--pass) 14%,var(--bg))}
.badge.FAILURE{color:var(--fail);border-color:var(--fail);background:color-mix(in srgb,var(--fail) 12%,var(--bg))}
.badge.NA{color:var(--na);border-color:var(--na);background:color-mix(in srgb,var(--na) 14%,var(--bg))}
tr.FAILURE td{background:color-mix(in srgb,var(--fail) 7%,transparent)}
tbody tr:hover td{background:color-mix(in srgb,var(--text) 6%,transparent)}
a.mod{color:var(--accent);cursor:pointer}
nav{display:flex;gap:6px;flex-wrap:wrap;margin-bottom:12px}
nav button,.tool button{border:1px solid var(--line);background:var(--card);color:var(--text);padding:6px 14px;border-radius:20px;cursor:pointer;font:inherit}
nav button.on{background:var(--btn);border-color:var(--btn);color:#fff}
nav button{border-radius:4px!important}.tool button{border-radius:4px!important}
.tool{display:flex;gap:10px;flex-wrap:wrap;align-items:center;margin-bottom:12px}
.tool input,.tool select,td input,td select{font:inherit;color:var(--text);background:var(--bg);border:1px solid var(--line);border-radius:6px;padding:4px 8px}
td input{width:100%;min-width:110px}
.savebtn{margin-left:auto;background:var(--btn)!important;color:#fff!important;border-color:var(--btn)!important}
.savebtn:disabled{background:var(--line)!important;color:var(--muted)!important;border-color:var(--line)!important;cursor:not-allowed}
#toast{position:fixed;top:16px;right:20px;background:var(--pass);color:#fff;padding:8px 16px;border-radius:8px;opacity:0;transition:opacity .25s;pointer-events:none;z-index:10}
#toast.show{opacity:1}#toast.err{background:var(--fail)}
details summary{cursor:pointer;color:var(--accent)}
pre{margin:6px 0 0;white-space:pre-wrap;word-break:break-word;font:12px/1.4 ui-monospace,Consolas,monospace;max-width:640px}
</style></head><body>
<header><h1>Firebolt Native Test Report</h1><span class="muted" id="gen"></span></header>
<div id="toast"></div>
<main>
<details class="panel" id="device"><summary><b>Device Details</b> <span class="muted" id="devsum"></span></summary>
<p><b>Device IP:</b> <span id="devip"></span></p>
<p><b>Total execution time:</b> <span id="devtime"></span></p>
<p><b>Version:</b> <span id="devver" style="white-space:pre-wrap;overflow-wrap:anywhere"></span></p></details>
<div class="cards" id="cards"></div>
<div class="panel"><h2>Summary</h2>
<table id="summary"><thead><tr><th>S.No.</th><th>Module</th><th>Total</th><th>SUCCESS</th><th>FAILURE</th><th>N/A</th><th>RDK Issue</th><th style="width:25%">Status</th></tr></thead><tbody></tbody></table></div>
<div class="panel"><nav id="nav"></nav>
<div class="tool">
<input id="q" type="search" placeholder="Filter API / log text" oninput="render()">
<select id="sf" onchange="render()"><option value="">All statuses</option><option>SUCCESS</option><option>FAILURE</option><option>N/A</option></select>
<select id="jf" onchange="render()"><option value="">Jira: any</option><option value="__none__">No Jira</option></select>
<button onclick="clearEdits()">Clear Jira edits</button>
<button id="save" class="savebtn" onclick="save()" disabled>Save</button>
</div>
<table id="tbl"><thead><tr><th>S.No.</th><th id="modh" hidden>Module</th><th>API</th><th>Status</th><th>Log Data</th><th>Jira</th><th>Issue Type</th><th>Remarks</th></tr></thead><tbody></tbody></table>
</div></main>
<script>
var D=[],MODS=[],cur=null,STATUSES=["SUCCESS","FAILURE","N/A"];
var KEY="fbn-edits:"+(document.title);
function R(m,a,s,l){if(MODS.indexOf(m)<0)MODS.push(m);D.push({m:m,a:a,s:s,l:l,n:D.filter(function(x){return x.m===m}).length+1})}
EOT
cat "$DATA_TMP"
printf 'var GENERATED="%s";\n' "$(date '+%Y-%m-%d %H:%M:%S')"
printf '%s\n%s\n' "$DEVICE_IP" "$EXECUTION_TIME" |
    awk '{
        gsub(/\\/, "\\\\"); gsub(/"/, "\\\""); gsub(/\r/, ""); gsub(/<\//, "<\\/")
        printf "var %s=\"%s\";\n", (NR == 1 ? "DEVICE_IP" : "EXECUTION_TIME"), $0
    }'
# Device /version.txt as a JS string (empty when unavailable).
if [ -r /version.txt ]; then
    awk 'BEGIN { printf "var VERSION=\"" }
         { gsub(/\\/, "\\\\"); gsub(/"/, "\\\""); gsub(/\r/, ""); gsub(/<\//, "<\\/"); printf "%s\\n", $0 }
         END { print "\";" }' /version.txt
else
    echo 'var VERSION="";'
fi
cat <<'EOT'
var E={},dirty=false,toastTimer;try{E=JSON.parse(localStorage.getItem(KEY)||"{}")}catch(e){}
// E holds the saved edits; W is the working copy changed by the user until Save.
var W=JSON.parse(JSON.stringify(E));
function id(r){return r.m+"\u0001"+r.a+"\u0001"+r.n}
function ed(r){return W[id(r)]||{}}
function setDirty(d){dirty=d;document.getElementById("save").disabled=!d}
function toast(msg,err){var t=document.getElementById("toast");t.textContent=msg;t.className="show"+(err?" err":"");
 clearTimeout(toastTimer);toastTimer=setTimeout(function(){t.className=""},2500)}
function save(){
 try{localStorage.setItem(KEY,JSON.stringify(W))}catch(e){toast("Save failed: "+e.message,true);return}
 E=JSON.parse(JSON.stringify(W));setDirty(false);toast("Saved")}
window.onbeforeunload=function(){return dirty?"You have unsaved changes":undefined};
function esc(s){return String(s).replace(/[&<>"]/g,function(c){return{"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;"}[c]})}
function cls(s){return s==="N/A"?"NA":s}
function stats(rows){var c={t:rows.length,SUCCESS:0,FAILURE:0,"N/A":0,jira:0};
 rows.forEach(function(r){c[r.s]++;if((ed(r).type||"")==="RDK Issue")c.jira++});return c}
function bar(c){var t=c.t||1;return '<div class="bar"><i class="p" style="width:'+c.SUCCESS*100/t+'%"></i><i class="f" style="width:'+c.FAILURE*100/t+'%"></i><i class="n" style="width:'+c["N/A"]*100/t+'%"></i></div>'}
// Jira filter lists every Jira id currently entered, plus "No Jira".
function jiraOptions(){
 var sel=document.getElementById("jf"),keep=sel.value,ids=[];
 D.forEach(function(r){var j=(ed(r).jira||"").trim();if(j&&ids.indexOf(j)<0)ids.push(j)});
 ids.sort();
 if(keep&&keep!=="__none__"&&ids.indexOf(keep)<0)keep="";
 sel.innerHTML='<option value="">Jira: any</option>'+ids.map(function(j){return '<option value="'+esc(j)+'">'+esc(j)+'</option>'}).join("")+'<option value="__none__">No Jira</option>';
 sel.value=keep;
}
function summary(){
 jiraOptions();
 var tot=stats(D),pr=(tot.SUCCESS+tot.FAILURE)?(tot.SUCCESS*100/(tot.SUCCESS+tot.FAILURE)).toFixed(1):"0.0";
 document.getElementById("cards").innerHTML=
  [["Pass %",pr+"%",""],["Total",tot.t,""],["SUCCESS",tot.SUCCESS,"SUCCESS-c"],["FAILURE",tot.FAILURE,"FAILURE-c"],["N/A",tot["N/A"],"NA-c"],["RDK Issue",tot.jira,""]]
  .map(function(x){return '<div class="card"><div class="l">'+x[0]+'</div><div class="v '+x[2]+'">'+x[1]+'</div></div>'}).join("");
 var h="";MODS.forEach(function(m,i){var c=stats(D.filter(function(r){return r.m===m}));
  h+='<tr><td>'+(i+1)+'</td><td><a class="mod" data-m="'+esc(m)+'">'+esc(m)+'</a></td><td>'+c.t+'</td><td class="SUCCESS-c">'+c.SUCCESS+'</td><td class="FAILURE-c">'+c.FAILURE+'</td><td class="NA-c">'+c["N/A"]+'</td><td>'+c.jira+'</td><td>'+bar(c)+'</td></tr>'});
 h+='<tr><td></td><td><b>Total</b></td><td><b>'+tot.t+'</b></td><td class="SUCCESS-c"><b>'+tot.SUCCESS+'</b></td><td class="FAILURE-c"><b>'+tot.FAILURE+'</b></td><td class="NA-c"><b>'+tot["N/A"]+'</b></td><td><b>'+tot.jira+'</b></td><td>'+bar(tot)+'</td></tr>';
 document.querySelector("#summary tbody").innerHTML=h;
 document.querySelectorAll("a.mod").forEach(function(a){a.onclick=function(){cur=a.dataset.m;render();window.scrollTo(0,document.getElementById("nav").offsetTop-10)}});
}
function render(){
 var nav=document.getElementById("nav");
 var ALL="__all__";
 nav.innerHTML='<button data-m="'+ALL+'" class="'+(cur===ALL?"on":"")+'">All modules</button>'+MODS.map(function(m){return '<button data-m="'+esc(m)+'" class="'+(m===cur?"on":"")+'">'+esc(m)+'</button>'}).join("");
 nav.querySelectorAll("button").forEach(function(b){b.onclick=function(){cur=b.dataset.m;render()}});
 var q=document.getElementById("q").value.toLowerCase(),sf=document.getElementById("sf").value,jf=document.getElementById("jf").value;
 var rows=D.filter(function(r){
  if(cur!==ALL&&r.m!==cur)return false;if(sf&&r.s!==sf)return false;
  var e=ed(r);var j=(e.jira||"").trim();if(jf==="__none__"?j:(jf&&j!==jf))return false;
  return !q||(r.a+" "+r.l+" "+(e.jira||"")+" "+(e.remarks||"")).toLowerCase().indexOf(q)>=0});
 document.getElementById("modh").hidden=(cur!==ALL);
 var types=["","RDK Issue","Test Issue","Env Issue","Other"];
 document.querySelector("#tbl tbody").innerHTML=rows.map(function(r){var e=ed(r),k=esc(id(r));
  return '<tr class="'+r.s.replace("/","")+'"><td>'+r.n+'</td>'+(cur===ALL?'<td>'+esc(r.m)+'</td>':'')+'<td>'+esc(r.a)+'</td><td class="st"><span class="badge '+cls(r.s)+'">'+r.s+'</span></td>'+
  '<td>'+(r.l?'<details><summary>'+esc(r.l.split("\n")[0].slice(0,60))+'</summary><pre>'+esc(r.l)+'</pre></details>':'')+'</td>'+
  '<td><input data-k="'+k+'" data-f="jira" value="'+esc(e.jira||"")+'" placeholder="JIRA-123"></td>'+
  '<td><select data-k="'+k+'" data-f="type">'+types.map(function(t){return '<option'+(t===(e.type||"")?" selected":"")+'>'+t+'</option>'}).join("")+'</select></td>'+
  '<td><input data-k="'+k+'" data-f="remarks" value="'+esc(e.remarks||"")+'"></td></tr>'}).join("");
 document.querySelectorAll("#tbl [data-k]").forEach(function(el){el.oninput=el.onchange=function(){
  var o=W[el.dataset.k]||(W[el.dataset.k]={});if(o[el.dataset.f]===el.value)return;o[el.dataset.f]=el.value;setDirty(true);summary()}});
}
function clearEdits(){if(confirm("Clear all Jira / Issue Type / Remarks edits?")){W={};setDirty(true);summary();render()}}
(function(){var v=VERSION.replace(/\s+$/,"");document.getElementById("devver").textContent=v||"/version.txt not available on this device";
 var m=v.match(/^\s*imagename\s*[:=]\s*(.+)$/im);document.getElementById("devsum").textContent=m?"- "+m[1].trim():(v?"- "+v.split("\n")[0]:"")})();
document.getElementById("devip").textContent=DEVICE_IP;
document.getElementById("devtime").textContent=EXECUTION_TIME;
document.getElementById("gen").textContent="Generated "+GENERATED;
cur=MODS[0]||null;summary();render();
</script></body></html>
EOT
} > "$HTML_FILE" || fail "could not create $HTML_FILE"
rm -f "$DATA_TMP"
echo "HTML dashboard saved to $HTML_FILE"
