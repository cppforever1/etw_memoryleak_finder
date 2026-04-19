#pragma once

#include <Windows.h>
#include <evntcons.h>

#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "heap_event_parser.h"

namespace etw_mlf
{

struct HeapAllocationRecord
{
    ULONG64 address = 0;
    ULONG64 heapHandle = 0;
    ULONG64 size = 0;
    DWORD threadId = 0;
    ULONGLONG timestamp = 0;
    std::vector<ULONG64> stack;
};

class AllocationTracker
{
public:
    void Track(const EVENT_RECORD *eventRecord, const ParsedHeapEvent &parsed, std::vector<ULONG64> stack);
    std::unordered_map<ULONG64, HeapAllocationRecord> Snapshot() const;

private:
    mutable std::mutex allocationsMutex_;
    std::unordered_map<ULONG64, HeapAllocationRecord> liveAllocations_;
};

void DumpDetectedLeaks(
    const AllocationTracker &tracker,
    DWORD targetPid,
    const std::function<std::string(ULONG64)> &formatAddressFn,
    const std::function<std::string(ULONG64, int)> &formatHexFn);

} // namespace etw_mlf
