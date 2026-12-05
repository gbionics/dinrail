// SPDX-FileCopyrightText: Generative Bionics S.R.L.
// SPDX-License-Identifier: BSD-3-Clause

#include <dinrail/ISignalProducers.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#if defined(__APPLE__)
#include <sys/sysctl.h>
#endif
#endif

namespace dinrail
{

namespace
{

std::optional<std::string> trimmedNonEmpty(std::string value)
{
    // Drop trailing NULs and whitespace, which are common in system-provided identifiers
    auto isIgnored = [](unsigned char c) { return c == '\0' || std::isspace(c); };
    value.erase(std::find_if_not(value.rbegin(), value.rend(), isIgnored).base(), value.end());
    value.erase(value.begin(), std::find_if_not(value.begin(), value.end(), isIgnored));
    if (value.empty())
    {
        return std::nullopt;
    }
    return value;
}

#if defined(_WIN32)

std::optional<std::string> readMachineId()
{
    HKEY key{};
    // Use the 64-bit registry view, to obtain the same value from 32-bit and 64-bit processes
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE,
                      "SOFTWARE\\Microsoft\\Cryptography",
                      0,
                      KEY_READ | KEY_WOW64_64KEY,
                      &key)
        != ERROR_SUCCESS)
    {
        return std::nullopt;
    }
    char buffer[256];
    DWORD size = sizeof(buffer);
    DWORD type = 0;
    const LSTATUS status = RegQueryValueExA(key,
                                            "MachineGuid",
                                            nullptr,
                                            &type,
                                            reinterpret_cast<BYTE*>(buffer),
                                            &size);
    RegCloseKey(key);
    if (status != ERROR_SUCCESS || type != REG_SZ)
    {
        return std::nullopt;
    }
    return trimmedNonEmpty(std::string(buffer, size));
}

std::optional<std::string> readHostName()
{
    char buffer[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD size = sizeof(buffer);
    if (!GetComputerNameA(buffer, &size))
    {
        return std::nullopt;
    }
    return trimmedNonEmpty(std::string(buffer, size));
}

#else

std::optional<std::string> readMachineId()
{
#if defined(__APPLE__)
    // kern.uuid is the hardware UUID, i.e. the IOPlatformUUID
    char buffer[64];
    std::size_t size = sizeof(buffer);
    if (sysctlbyname("kern.uuid", buffer, &size, nullptr, 0) != 0 || size == 0)
    {
        return std::nullopt;
    }
    return trimmedNonEmpty(std::string(buffer, size));
#else
    for (const char* path : {"/etc/machine-id", "/var/lib/dbus/machine-id"})
    {
        std::ifstream file(path);
        std::string content;
        if (file && std::getline(file, content))
        {
            if (auto id = trimmedNonEmpty(std::move(content)))
            {
                return id;
            }
        }
    }
    return std::nullopt;
#endif
}

std::optional<std::string> readHostName()
{
    char buffer[256];
    if (gethostname(buffer, sizeof(buffer)) != 0)
    {
        return std::nullopt;
    }
    buffer[sizeof(buffer) - 1] = '\0';
    return trimmedNonEmpty(buffer);
}

#endif

} // namespace

std::optional<std::string> getDefaultProducerName()
{
    // The name never changes during the lifetime of a process, so compute it only once
    static const std::optional<std::string> name = [] {
        if (auto machineId = readMachineId())
        {
            return machineId;
        }
        return readHostName();
    }();
    return name;
}

} // namespace dinrail
