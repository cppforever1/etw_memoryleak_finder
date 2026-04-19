#include "symbol_resolver.h"

#include <DbgHelp.h>

#include <array>
#include <iomanip>
#include <sstream>

#include <spdlog/spdlog.h>

namespace etw_mlf
{

namespace
{

std::string FormatHexValue(ULONG64 value, int width)
{
    std::ostringstream out;
    out << "0x" << std::hex << std::setw(width) << std::setfill('0') << value
        << std::dec << std::setfill(' ');
    return out.str();
}

} // namespace

bool SymbolResolver::Initialize(HANDLE processHandle)
{
    if (processHandle == nullptr || processHandle == INVALID_HANDLE_VALUE)
    {
        return false;
    }

    std::lock_guard<std::mutex> lock(symbolMutex_);

    DWORD symOptions = SymGetOptions();
    symOptions |= SYMOPT_DEFERRED_LOADS | SYMOPT_UNDNAME | SYMOPT_LOAD_LINES;
    SymSetOptions(symOptions);

    if (!SymInitialize(processHandle, nullptr, TRUE))
    {
        const DWORD invadeError = GetLastError();
        spdlog::warn(
            "SymInitialize(invadeProcess=TRUE) failed. LastError={} (0x{:08X}). Retrying without module invade.",
            invadeError,
            invadeError);

        if (!SymInitialize(processHandle, nullptr, FALSE))
        {
            const DWORD retryError = GetLastError();
            spdlog::warn(
                "SymInitialize(invadeProcess=FALSE) failed. LastError={} (0x{:08X})",
                retryError,
                retryError);
            return false;
        }
    }

    processHandle_ = processHandle;
    initialized_ = true;
    return true;
}

void SymbolResolver::Cleanup()
{
    std::lock_guard<std::mutex> lock(symbolMutex_);
    if (!initialized_ || processHandle_ == nullptr)
    {
        return;
    }

    if (!SymCleanup(processHandle_))
    {
        spdlog::warn("SymCleanup failed. LastError={}", GetLastError());
    }

    initialized_ = false;
    processHandle_ = nullptr;
}

std::string SymbolResolver::FormatAddress(ULONG64 address)
{
    std::ostringstream out;
    out << FormatHexValue(address, 16);

    std::lock_guard<std::mutex> lock(symbolMutex_);
    if (!initialized_ || processHandle_ == nullptr)
    {
        return out.str();
    }

    constexpr size_t kSymbolBufferSize = sizeof(SYMBOL_INFO) + MAX_SYM_NAME;
    std::array<unsigned char, kSymbolBufferSize> symbolBuffer{};
    auto *symbol = reinterpret_cast<SYMBOL_INFO *>(symbolBuffer.data());
    symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
    symbol->MaxNameLen = MAX_SYM_NAME;

    DWORD64 displacement = 0;
    if (!SymFromAddr(processHandle_, address, &displacement, symbol))
    {
        return out.str();
    }

    IMAGEHLP_MODULE64 moduleInfo{};
    moduleInfo.SizeOfStruct = sizeof(moduleInfo);
    if (SymGetModuleInfo64(processHandle_, address, &moduleInfo))
    {
        out << " " << moduleInfo.ModuleName << "!";
    }
    else
    {
        out << " ";
    }

    out << symbol->Name;
    if (displacement != 0)
    {
        out << " +0x" << std::hex << displacement << std::dec;
    }

    IMAGEHLP_LINE64 lineInfo{};
    lineInfo.SizeOfStruct = sizeof(lineInfo);
    DWORD lineDisplacement = 0;
    if (SymGetLineFromAddr64(processHandle_, address, &lineDisplacement, &lineInfo))
    {
        out << " (" << lineInfo.FileName << ":" << lineInfo.LineNumber;
        if (lineDisplacement != 0)
        {
            out << " +0x" << std::hex << lineDisplacement << std::dec;
        }
        out << ")";
    }

    return out.str();
}

bool SymbolResolver::IsInitialized() const
{
    std::lock_guard<std::mutex> lock(symbolMutex_);
    return initialized_;
}

SymbolResolver::~SymbolResolver()
{
    Cleanup();
}

} // namespace etw_mlf
