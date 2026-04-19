#pragma once

#include <Windows.h>

#include <string>

namespace etw_mlf
{

enum class LogMode
{
    Summary,
    Verbose,
};

struct CliOptions
{
    bool hasPid = false;
    bool hasExe = false;
    DWORD pid = 0;
    std::wstring exePath;
    LogMode logMode = LogMode::Summary;
};

std::wstring Utf8ToWide(const std::string &text);
bool ParseOptions(int argc, char **argv, CliOptions &options);

} // namespace etw_mlf
