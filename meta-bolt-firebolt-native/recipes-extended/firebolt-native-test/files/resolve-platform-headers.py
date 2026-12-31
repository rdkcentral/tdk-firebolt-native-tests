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

"""Collect Firebolt client and transport headers for an RDK-E release.

Given an RDK-E middleware release it finds the exact component versions the
release ships and fetches only their headers:

  middleware-manifest-rdke @ <MIDDLEWARE_VERSION>
    middleware-generic submanifest -> meta-rdk-video tag
  meta-rdk-video @ tag
    firebolt-cpp-client and firebolt-cpp-transport recipes -> SRC_URI and sha256

Headers are written to <firebolt-out>/{client,transport}/include.
GoogleTest and nlohmann-json are supplied by the Yocto recipe dependencies.
Nothing here is compiled.
"""
import argparse
import hashlib
import os
import re
import shutil
import ssl
import subprocess
import sys
import tarfile
import urllib.request
import xml.etree.ElementTree as ET

GITHUB = "https://github.com/rdkcentral"


# Prefix progress messages so header-resolution output is identifiable in build logs.
def log(msg):
    print("resolve-platform-headers: " + msg, flush=True)


# Stop the header task with a clear error instead of continuing with incomplete inputs.
def fail(msg):
    print("resolve-platform-headers: ERROR: " + msg, file=sys.stderr, flush=True)
    sys.exit(1)


# Run required external tools and turn command failures into consistent task errors.
def run(*cmd, **kw):
    try:
        subprocess.run(cmd, check=True, **kw)
    except (subprocess.CalledProcessError, OSError) as exc:
        fail("command failed: %s (%s)" % (" ".join(cmd), exc))


# Fetch only the requested repository revision to obtain release-specific build metadata.
def git_clone(url, ref, dest):
    run("git", "-c", "advice.detachedHead=false", "clone", "-q", "--depth", "1", "--branch", ref, url, dest)


# Strip Git ref prefixes so manifest revisions can be used as clone branch arguments.
def tag_of(revision):
    return re.sub(r"^refs/(tags|heads)/", "", revision)


# Read recipe and manifest text while tolerating non-UTF-8 bytes in upstream files.
def read(path):
    with open(path, encoding="utf-8", errors="replace") as fh:
        return fh.read()


# Retry transient download failures before reporting an unavailable source.
def fetch_attempt(url, dest, context=None):
    last = None
    for _ in range(3):
        try:
            kwargs = {"timeout": 120}
            if context is not None:
                kwargs["context"] = context
            with urllib.request.urlopen(url, **kwargs) as resp, open(dest, "wb") as out:
                shutil.copyfileobj(resp, out)
            return
        except OSError as exc:
            last = exc
    raise last


# Hash cached archives in chunks to check recipe checksums without loading entire files.
def sha256_of(path):
    digest = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


# Find the layer revision selected by the middleware manifest rather than guessing a version.
def manifest_revision(xml_path, project):
    for node in ET.parse(xml_path).getroot().iter("project"):
        if node.get("name") == project:
            return tag_of(node.get("revision"))
    fail("%s is not listed in %s" % (project, xml_path))


# Locate the nested manifest that identifies the Firebolt metadata layer.
def submanifest(xml_path, name):
    """(project, manifest-name, tag) of a <submanifest> entry."""
    for node in ET.parse(xml_path).getroot().iter("submanifest"):
        if node.get("name") == name:
            return node.get("project"), node.get("manifest-name"), tag_of(node.get("revision"))
    fail("submanifest %s is not listed in %s" % (name, xml_path))


# Resolve a recipe's source archive URL and checksum after expanding supported variables.
def src_uri_tarball(recipe_text, subst):
    """First tarball in SRC_URI, variables substituted, plus its sha256."""
    match = re.search(r'^SRC_URI\s*[?:]?=\s*"((?:[^"\\]|\\.)*)"', recipe_text, re.M | re.S)
    if not match:
        return None, None
    for token in re.sub(r"\\\s*\n", " ", match.group(1)).split():
        for key, value in subst.items():
            token = token.replace("${%s}" % key, value)
        if "://" in token and re.search(r"\.tar\.(xz|gz|bz2)$", token):
            if token.startswith("http://"):
                token = "https://" + token[len("http://"):]
            sha = re.search(r'SRC_URI\[sha256sum\]\s*=\s*"([0-9a-f]{64})"', recipe_text)
            return token, sha.group(1) if sha else None
    return None, None


# Reuse or fetch source archives and reject downloads that mismatch the recipe checksum.
def download(url, sha, cache):
    os.makedirs(cache, exist_ok=True)
    dest = os.path.join(cache, os.path.basename(url))
    if not (os.path.exists(dest) and sha and sha256_of(dest) == sha):
        log("downloading " + url)
        try:
            fetch_attempt(url, dest)
        except OSError as exc:
            if "CERTIFICATE_VERIFY_FAILED" not in str(exc):
                fail("download failed: %s (%s)" % (url, exc))
            log("TLS verification failed for %s; retrying once with verification disabled" % url)
            log("the download will be accepted only if its recipe SHA-256 matches")
            try:
                fetch_attempt(url, dest, ssl._create_unverified_context())
            except OSError as retry_exc:
                fail("download failed: %s (%s)" % (url, retry_exc))
    if sha and sha256_of(dest) != sha:
        try:
            os.unlink(dest)
        except FileNotFoundError:
            pass
        fail("sha256 mismatch for %s" % url)
    return dest


# Copy only selected archive files into the header layout expected by the compiler.
def extract(tarball, prefix_to_dest, out):
    """Copy files under <top>/<prefix> to out/<dest> for each mapping."""
    with tarfile.open(tarball) as tar:
        top = tar.getnames()[0].split("/")[0]
        for member in tar.getmembers():
            if not member.isfile():
                continue
            rel = member.name[len(top) + 1:]
            for prefix, dest in prefix_to_dest.items():
                if rel == prefix or (prefix.endswith("/") and rel.startswith(prefix)):
                    target = os.path.join(out, dest + rel[len(prefix):])
                    os.makedirs(os.path.dirname(target), exist_ok=True)
                    with tar.extractfile(member) as src, open(target, "wb") as dst:
                        shutil.copyfileobj(src, dst)
                    break


# Resolve release-selected sources and collect the Firebolt client and transport headers.
def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--middleware-version", required=True)
    ap.add_argument("--firebolt-out", required=True,
                    help="directory that gets client/include and transport/include")
    ap.add_argument("--work", required=True, help="scratch directory for clones")
    ap.add_argument("--cache", required=True, help="tarball download cache")
    args = ap.parse_args()
    for path in (args.firebolt_out, args.work):
        shutil.rmtree(path, ignore_errors=True)
        os.makedirs(path)

    mm = os.path.join(args.work, "middleware-manifest-rdke")
    git_clone(GITHUB + "/middleware-manifest-rdke", args.middleware_version, mm)
    manifest = os.path.join(mm, "rdke-middleware.xml")
    report = []

    # Firebolt C++ client/transport: middleware-generic submanifest ->
    # meta-rdk-video -> recipes-extended/firebolt-cpp-*/ (PV and release tarball)
    sub_project, sub_file, sub_tag = submanifest(manifest, "middleware-generic")
    gen = os.path.join(args.work, sub_project)
    git_clone(GITHUB + "/" + sub_project, sub_tag, gen)
    video_tag = manifest_revision(os.path.join(gen, sub_file), "meta-rdk-video")
    log("middleware-generic %s -> meta-rdk-video %s" % (sub_tag, video_tag))
    video = os.path.join(args.work, "meta-rdk-video")
    git_clone(GITHUB + "/meta-rdk-video", video_tag, video)
    for comp in ("client", "transport"):
        name = "firebolt-cpp-" + comp
        recipe_dir = os.path.join(video, "recipes-extended", name)
        recipes = sorted(f for f in os.listdir(recipe_dir) if f.endswith(".bb")) \
            if os.path.isdir(recipe_dir) else []
        if not recipes:
            fail("%s recipe is not in meta-rdk-video %s" % (name, video_tag))
        text = read(os.path.join(recipe_dir, recipes[0]))
        pv = re.search(r'^PV\s*=\s*"([^"]+)"', text, re.M)
        if not pv:
            fail("no PV in the %s recipe" % name)
        url, sha = src_uri_tarball(text, {"PV": pv.group(1), "BPN": name,
                                          "BP": "%s-%s" % (name, pv.group(1))})
        if not url or not sha:
            fail("no release tarball / sha256 in the %s recipe" % name)
        report.append((name, pv.group(1), url))
        extract(download(url, sha, args.cache), {"include/": comp + "/include/"}, args.firebolt_out)

    for name, version, url in report:
        log("%-22s %-8s %s" % (name, version, url))
    log("firebolt headers written to %s" % args.firebolt_out)


if __name__ == "__main__":
    main()
