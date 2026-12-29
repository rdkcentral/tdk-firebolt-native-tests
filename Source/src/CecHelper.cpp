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

#include "CecHelper.h"

#include "ResolutionHelper.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <sstream>
#include <thread>

namespace
{

std::string envOr(const char* name, const char* fallback)
{
    const char* v = std::getenv(name);
    return (v && *v) ? std::string(v) : std::string(fallback);
}

// Minimal HTTP/1.0 JSON-RPC POST over a raw TCP socket (read until EOF).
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

// Reads a true/false value, e.g. "enabled":false or "success":true.
bool jsonBool(const std::string& j, const std::string& key, bool& out)
{
    const auto k = j.find("\"" + key + "\"");
    if (k == std::string::npos)
    {
        return false;
    }
    auto p = j.find(':', k);
    if (p == std::string::npos)
    {
        return false;
    }
    ++p;
    while (p < j.size() && std::isspace(static_cast<unsigned char>(j[p])))
    {
        ++p;
    }
    if (p >= j.size())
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

// One org.rdk.HdmiCecSource.<method> call. params is "" for no params.
bool thunderCall(const std::string& method, const std::string& params,
                 std::string& body)
{
    static int id = 500;
    std::ostringstream req;
    req << "{\"jsonrpc\":\"2.0\",\"id\":" << id++
        << ",\"method\":\"org.rdk.HdmiCecSource." << method << "\"";
    if (!params.empty())
    {
        req << ",\"params\":" << params;
    }
    req << "}";

    return httpPostJson(envOr("THUNDER_HOST", "127.0.0.1"),
                        ResolutionHelper::getThunderPort(), "/jsonrpc", req.str(),
                        envOr("THUNDER_TOKEN", ""), body);
}

} // namespace

namespace CecHelper
{

bool isThunderReachable()
{
    std::string body;
    return thunderCall("getEnabled", "", body);
}

bool getEnabled(bool& enabled)
{
    std::string body;
    if (!thunderCall("getEnabled", "", body))
    {
        return false;
    }
    return jsonBool(body, "enabled", enabled);
}

bool setEnabled(bool enabled, int timeoutMs)
{
    // 1. Ask Thunder to switch CEC on/off.
    const std::string params =
        std::string("{\"enabled\":") + (enabled ? "true" : "false") + "}";
    std::string body;
    if (!thunderCall("setEnabled", params, body))
    {
        return false;
    }
    bool success = false;
    if (!jsonBool(body, "success", success) || !success)
    {
        return false;
    }

    // 2. Verify: poll getEnabled() until it reports the requested value.
    const int waitMs = timeoutMs > 0 ? timeoutMs : 15000;
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(waitMs);
    do
    {
        bool cur = false;
        if (getEnabled(cur) && cur == enabled)
        {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    } while (std::chrono::steady_clock::now() < deadline);

    return false;
}

bool getActiveSourceStatus(bool& active)
{
    std::string body;
    if (!thunderCall("getActiveSourceStatus", "", body))
    {
        return false;
    }
    return jsonBool(body, "status", active);
}

bool performOTPAction()
{
    std::string body;
    if (!thunderCall("performOTPAction", "", body))
    {
        return false;
    }
    bool success = false;
    return jsonBool(body, "success", success) && success;
}

bool getOTPEnabled()
{
    std::string body;
    return thunderCall("getOTPEnabled", "", body);
}

} // namespace CecHelper
