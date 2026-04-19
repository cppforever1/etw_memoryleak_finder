#pragma once

#include <Windows.h>

#include <mutex>
#include <string>

namespace etw_mlf
{

class SymbolResolver
{
public:
    bool Initialize(HANDLE processHandle);
    void Cleanup();
    std::string FormatAddress(ULONG64 address);
    bool IsInitialized() const;

    ~SymbolResolver();

private:
    HANDLE processHandle_ = nullptr;
    bool initialized_ = false;
    mutable std::mutex symbolMutex_;
};

} // namespace etw_mlf
