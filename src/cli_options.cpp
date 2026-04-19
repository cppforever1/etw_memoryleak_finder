#include "cli_options.h"

#include <string>

namespace etw_mlf
{

namespace
{

bool ParsePidValue(const std::string &text, DWORD &pidOut)
{
    try
    {
        const unsigned long parsed = std::stoul(text);
        if (parsed == 0 || parsed > 0xFFFFFFFFUL)
        {
            return false;
        }

        pidOut = static_cast<DWORD>(parsed);
        return true;
    }
    catch (...)
    {
        return false;
    }
}

bool ParseLogModeValue(const std::string &text, LogMode &modeOut)
{
    if (text == "summary")
    {
        modeOut = LogMode::Summary;
        return true;
    }

    if (text == "verbose")
    {
        modeOut = LogMode::Verbose;
        return true;
    }

    return false;
}

} // namespace

std::wstring Utf8ToWide(const std::string &text)
{
    if (text.empty())
    {
        return L"";
    }

    const int sizeNeeded = MultiByteToWideChar(
        CP_UTF8,
        0,
        text.c_str(),
        static_cast<int>(text.size()),
        nullptr,
        0);

    if (sizeNeeded <= 0)
    {
        return L"";
    }

    std::wstring wide(static_cast<size_t>(sizeNeeded), L'\0');
    const int converted = MultiByteToWideChar(
        CP_UTF8,
        0,
        text.c_str(),
        static_cast<int>(text.size()),
        wide.data(),
        sizeNeeded);

    if (converted <= 0)
    {
        return L"";
    }

    return wide;
}

bool ParseOptions(int argc, char **argv, CliOptions &options)
{
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];

        if (arg == "-pid")
        {
            if (options.hasPid || options.hasExe || i + 1 >= argc)
            {
                return false;
            }

            DWORD parsedPid = 0;
            if (!ParsePidValue(argv[i + 1], parsedPid))
            {
                return false;
            }

            options.hasPid = true;
            options.pid = parsedPid;
            ++i;
            continue;
        }

        if (arg == "-exe")
        {
            if (options.hasExe || options.hasPid || i + 1 >= argc)
            {
                return false;
            }

            options.exePath = Utf8ToWide(argv[i + 1]);
            if (options.exePath.empty())
            {
                return false;
            }

            options.hasExe = true;
            ++i;
            continue;
        }

        if (arg == "-log")
        {
            if (i + 1 >= argc)
            {
                return false;
            }

            if (!ParseLogModeValue(argv[i + 1], options.logMode))
            {
                return false;
            }

            ++i;
            continue;
        }

        return false;
    }

    return options.hasPid || options.hasExe;
}

} // namespace etw_mlf
