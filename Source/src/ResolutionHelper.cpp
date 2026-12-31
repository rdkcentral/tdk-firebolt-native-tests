/*
 * If not stated otherwise in this file or this component's Licenses.txt
 * file the following copyright and licenses apply:
 *
 * Copyright 2026 RDK Management
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ResolutionHelper.h"

#include "test_framework.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <thread>

namespace
{

// ---------------------------------------------------------------------------
// Env helpers.
// ---------------------------------------------------------------------------
std::string envOr(const char* name, const char* fallback)
{
    const char* v = std::getenv(name);
    return (v && *v) ? std::string(v) : std::string(fallback);
}

int envInt(const char* name, int fallback)
{
    const char* v = std::getenv(name);
    return (v && *v) ? std::atoi(v) : fallback;
}

// ---------------------------------------------------------------------------
// Thunder port from yaml device.thunderPort. If it is missing or not a
// valid port, print a note once and use 9998.
// ---------------------------------------------------------------------------
int thunderPort()
{
    static const int port = []()
    {
        constexpr int kDefaultPort = 9998;
        const std::string cfg = apitest::config("device", "thunderPort");
        const int p = cfg.empty() ? 0 : std::atoi(cfg.c_str());
        if (p > 0 && p <= 65535)
        {
            return p;
        }
        std::cerr << "thunderPort taken as " << kDefaultPort
                  << " by default (device.thunderPort "
                  << (cfg.empty() ? "not set" : "invalid: '" + cfg + "'")
                  << " in yaml)" << std::endl;
        return kDefaultPort;
    }();
    return port;
}

// ---------------------------------------------------------------------------
// Minimal HTTP/1.0 JSON-RPC POST over a raw TCP socket. HTTP/1.0 gives a
// close-delimited, non-chunked response, so we just read until EOF.
// ---------------------------------------------------------------------------
bool httpPostJson(const std::string& host, int port, const std::string& path,
                  const std::string& body, const std::string& token,
                  std::string& out)
{
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
    {
        return false;
    }

    timeval tv{};
    tv.tv_sec = 5;
    tv.tv_usec = 0;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    if (::inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1)
    {
        ::close(fd);
        return false;
    }

    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0)
    {
        ::close(fd);
        return false;
    }

    std::ostringstream req;
    req << "POST " << path << " HTTP/1.0\r\n"
        << "Host: " << host << ":" << port << "\r\n"
        << "Content-Type: application/json\r\n";
    if (!token.empty())
    {
        req << "Authorization: Bearer " << token << "\r\n";
    }
    req << "Content-Length: " << body.size() << "\r\n"
        << "Connection: close\r\n\r\n"
        << body;

    const std::string reqStr = req.str();
    size_t sent = 0;
    while (sent < reqStr.size())
    {
        const ssize_t n = ::send(fd, reqStr.data() + sent, reqStr.size() - sent, 0);
        if (n <= 0)
        {
            ::close(fd);
            return false;
        }
        sent += static_cast<size_t>(n);
    }

    std::string resp;
    char buf[4096];
    for (;;)
    {
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0)
        {
            break;
        }
        resp.append(buf, static_cast<size_t>(n));
    }
    ::close(fd);

    const auto hdrEnd = resp.find("\r\n\r\n");
    out = (hdrEnd == std::string::npos) ? resp : resp.substr(hdrEnd + 4);
    return !out.empty();
}

// ---------------------------------------------------------------------------
// Tiny JSON field extractors (responses here are small and well-formed).
// ---------------------------------------------------------------------------
size_t valueStart(const std::string& j, const std::string& key)
{
    const auto k = j.find("\"" + key + "\"");
    if (k == std::string::npos)
    {
        return std::string::npos;
    }
    auto p = j.find(':', k);
    if (p == std::string::npos)
    {
        return std::string::npos;
    }
    ++p;
    while (p < j.size() && std::isspace(static_cast<unsigned char>(j[p])))
    {
        ++p;
    }
    return p < j.size() ? p : std::string::npos;
}

bool jsonBool(const std::string& j, const std::string& key, bool& out)
{
    const size_t p = valueStart(j, key);
    if (p == std::string::npos)
    {
        return false;
    }
    if (j.compare(p, 4, "true") == 0)
    {
        out = true;
        return true;
    }
    if (j.compare(p, 5, "false") == 0)
    {
        out = false;
        return true;
    }
    return false;
}

bool jsonInt(const std::string& j, const std::string& key, long& out)
{
    size_t p = valueStart(j, key);
    if (p == std::string::npos)
    {
        return false;
    }
    const size_t start = p;
    if (j[p] == '-' || j[p] == '+')
    {
        ++p;
    }
    while (p < j.size() && std::isdigit(static_cast<unsigned char>(j[p])))
    {
        ++p;
    }
    if (p == start)
    {
        return false;
    }
    out = std::stol(j.substr(start, p - start));
    return true;
}

bool jsonStr(const std::string& j, const std::string& key, std::string& out)
{
    size_t p = valueStart(j, key);
    if (p == std::string::npos || j[p] != '"')
    {
        return false;
    }
    ++p;
    const size_t start = p;
    while (p < j.size() && j[p] != '"')
    {
        if (j[p] == '\\')
        {
            ++p;
        }
        ++p;
    }
    out = j.substr(start, p - start);
    return true;
}

std::vector<std::string> jsonStrArray(const std::string& j, const std::string& key)
{
    std::vector<std::string> v;
    const auto k = j.find("\"" + key + "\"");
    if (k == std::string::npos)
    {
        return v;
    }
    const auto open = j.find('[', k);
    if (open == std::string::npos)
    {
        return v;
    }
    const auto close = j.find(']', open);
    if (close == std::string::npos)
    {
        return v;
    }
    size_t q = open;
    for (;;)
    {
        const auto s = j.find('"', q);
        if (s == std::string::npos || s > close)
        {
            break;
        }
        const auto e = j.find('"', s + 1);
        if (e == std::string::npos || e > close)
        {
            break;
        }
        v.push_back(j.substr(s + 1, e - s - 1));
        q = e + 1;
    }
    return v;
}

// ---------------------------------------------------------------------------
// One org.rdk.DisplaySettings.1.<method> call. `reachable` is set when the
// HTTP round trip worked, whatever the JSON-RPC result was.
// ---------------------------------------------------------------------------
bool thunderCall(const std::string& method, const std::string& params,
                 std::string& body)
{
    static int id = 100;
    std::ostringstream req;
    req << "{\"jsonrpc\":\"2.0\",\"id\":" << id++
        << ",\"method\":\"org.rdk.DisplaySettings.1." << method
        << "\",\"params\":" << params << "}";

    return httpPostJson(envOr("THUNDER_HOST", "127.0.0.1"),
                        thunderPort(), "/jsonrpc", req.str(),
                        envOr("THUNDER_TOKEN", ""), body);
}

std::string displayParams()
{
    return "{\"videoDisplay\":\"" + envOr("VIDEO_DISPLAY", "HDMI0") + "\"}";
}

} // namespace

namespace ResolutionHelper
{

std::vector<std::string> getSupportedResolutions()
{
    std::string body;
    if (!thunderCall("getSupportedResolutions", displayParams(), body))
    {
        return {};
    }
    return jsonStrArray(body, "supportedResolutions");
}

bool getCurrentResolution(std::string& name, long& width, long& height)
{
    std::string body;
    if (!thunderCall("getCurrentResolution", displayParams(), body))
    {
        return false;
    }
    return jsonStr(body, "resolution", name) && jsonInt(body, "w", width) &&
           jsonInt(body, "h", height);
}

std::string getCurrentResolution()
{
    std::string name;
    long w = 0;
    long h = 0;
    return getCurrentResolution(name, w, h) ? name : std::string();
}

bool setCurrentResolution(const std::string& resolution, int timeoutMs)
{
    if (resolution.empty())
    {
        return false;
    }

    // 1. Ask Thunder to switch.
    const std::string params = "{\"videoDisplay\":\"" +
                               envOr("VIDEO_DISPLAY", "HDMI0") +
                               "\",\"resolution\":\"" + resolution +
                               "\",\"persist\":false}";
    std::string body;
    if (!thunderCall("setCurrentResolution", params, body))
    {
        return false;
    }
    bool success = false;
    if (!jsonBool(body, "success", success) || !success)
    {
        return false;
    }

    // 2. Verify: poll getCurrentResolution() until it reports the target.
    const int waitMs = timeoutMs > 0 ? timeoutMs : envInt("RES_SETTLE_MS", 5000);
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(waitMs);
    do
    {
        std::string cur;
        long w = 0;
        long h = 0;
        if (getCurrentResolution(cur, w, h) && cur == resolution)
        {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    } while (std::chrono::steady_clock::now() < deadline);

    return false;
}

int getThunderPort()
{
    return thunderPort();
}

bool isThunderReachable()
{
    std::string body;
    return thunderCall("getCurrentResolution", displayParams(), body);
}

} // namespace ResolutionHelper
