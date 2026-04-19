#include "allocation_tracker.h"

#include <spdlog/spdlog.h>

#include <sstream>

namespace etw_mlf
{

void AllocationTracker::Track(const EVENT_RECORD *eventRecord, const ParsedHeapEvent &parsed, std::vector<ULONG64> stack)
{
    std::lock_guard<std::mutex> lock(allocationsMutex_);

    if (parsed.kind == HeapEventKind::Alloc)
    {
        HeapAllocationRecord record{};
        record.address = parsed.address;
        record.heapHandle = parsed.heapHandle;
        record.size = parsed.size;
        record.threadId = eventRecord->EventHeader.ThreadId;
        record.timestamp = static_cast<ULONGLONG>(eventRecord->EventHeader.TimeStamp.QuadPart);
        record.stack = std::move(stack);
        liveAllocations_[parsed.address] = std::move(record);
        return;
    }

    if (parsed.kind == HeapEventKind::Free)
    {
        liveAllocations_.erase(parsed.address);
        return;
    }

    if (parsed.kind == HeapEventKind::Realloc)
    {
        if (parsed.oldAddress != 0)
        {
            liveAllocations_.erase(parsed.oldAddress);
        }

        if (parsed.address != 0)
        {
            HeapAllocationRecord record{};
            record.address = parsed.address;
            record.heapHandle = parsed.heapHandle;
            record.size = parsed.size;
            record.threadId = eventRecord->EventHeader.ThreadId;
            record.timestamp = static_cast<ULONGLONG>(eventRecord->EventHeader.TimeStamp.QuadPart);
            record.stack = std::move(stack);
            liveAllocations_[parsed.address] = std::move(record);
        }
    }
}

std::unordered_map<ULONG64, HeapAllocationRecord> AllocationTracker::Snapshot() const
{
    std::lock_guard<std::mutex> lock(allocationsMutex_);
    return liveAllocations_;
}

void DumpDetectedLeaks(
    const AllocationTracker &tracker,
    DWORD targetPid,
    const std::function<std::string(ULONG64)> &formatAddressFn,
    const std::function<std::string(ULONG64, int)> &formatHexFn)
{
    const std::unordered_map<ULONG64, HeapAllocationRecord> snapshot = tracker.Snapshot();

    if (snapshot.empty())
    {
        spdlog::info("No outstanding heap allocations were tracked for PID={}", targetPid);
        return;
    }

    ULONG64 totalBytes = 0;
    for (const auto &entry : snapshot)
    {
        totalBytes += entry.second.size;
    }

    spdlog::warn(
        "Potential leaks detected for PID={}: count={} totalSize={} bytes",
        targetPid,
        snapshot.size(),
        totalBytes);

    for (const auto &entry : snapshot)
    {
        const HeapAllocationRecord &record = entry.second;
        spdlog::warn(
            "LEAK addr={} size={} heap={} tid={} timestamp={}",
            formatHexFn(record.address, 16),
            record.size,
            formatHexFn(record.heapHandle, 16),
            record.threadId,
            record.timestamp);

        if (!record.stack.empty())
        {
            std::ostringstream stackLine;
            stackLine << "  stack:";
            for (ULONG64 frame : record.stack)
            {
                stackLine << " " << formatAddressFn(frame);
            }
            spdlog::warn("{}", stackLine.str());
        }
    }
}

} // namespace etw_mlf
