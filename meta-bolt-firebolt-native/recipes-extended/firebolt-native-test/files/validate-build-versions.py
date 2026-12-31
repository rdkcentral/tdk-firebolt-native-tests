#!/usr/bin/env python3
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

"""Require explicit middleware/base versions and verify their exact release tags."""

import os
import re
import subprocess
import sys


REPOSITORIES = {
    "MIDDLEWARE_VERSION": "https://github.com/rdkcentral/middleware-manifest-rdke.git",
    "BASE_BOLT_VERSION": "https://github.com/rdkcentral/meta-bolt-distro.git",
}


def validate_versions():
    versions = {}
    for name in REPOSITORIES:
        value = os.environ.get(name, "")
        if not value:
            raise ValueError(f"{name} is required; export it explicitly before building.")
        if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]*", value):
            raise ValueError(f"Invalid {name} '{value}': expected a release tag, not a path or URL.")
        versions[name] = value

    for name, value in versions.items():
        ref = f"refs/tags/{value}"
        result = subprocess.run(
            ["git", "check-ref-format", ref], capture_output=True, text=True, timeout=10,
        )
        if result.returncode:
            raise ValueError(f"Invalid {name} '{value}': not a valid Git tag.")

    environment = dict(os.environ, GIT_TERMINAL_PROMPT="0")
    for name, repository in REPOSITORIES.items():
        value = versions[name]
        ref = f"refs/tags/{value}"
        result = subprocess.run(
            ["git", "ls-remote", "--exit-code", "--tags", "--refs", repository, ref],
            capture_output=True, text=True, timeout=30, env=environment,
        )
        if result.returncode == 2:
            raise ValueError(f"Invalid {name} '{value}': release tag does not exist in {repository}.")
        if result.returncode:
            raise ValueError(
                f"Cannot validate {name} '{value}' against {repository}: "
                f"{result.stderr.strip() or 'git ls-remote failed'}. Check network/access."
            )
        if not any(line.split()[1:] == [ref] for line in result.stdout.splitlines()):
            raise ValueError(f"Invalid {name} '{value}': exact release tag was not returned.")
        print(f"Validated {name}={value}", flush=True)


def main():
    try:
        validate_versions()
    except (ValueError, OSError, subprocess.TimeoutExpired) as exc:
        print(f"Version validation failed: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
