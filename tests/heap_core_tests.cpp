#include <Windows.h>
#include <evntcons.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <vector>

#include "allocation_tracker.h"
#include "heap_event_parser.h"

namespace
{

void Assert(bool condition, const char *message)
{
    if (!condition)
    {
        std::cerr << "Test failed: " << message << std::endl;
        std::exit(1);
    }
}

template <typename T>
void WriteWord(std::vector<std::uint8_t> &data, T value)
{
    const size_t current = data.size();
    data.resize(current + sizeof(T));
    std::memcpy(data.data() + current, &value, sizeof(T));
}

void TestParseAlloc64()
{
    std::vector<std::uint8_t> payload;
    WriteWord<std::uint64_t>(payload, 0x1111111111111111ULL);
    WriteWord<std::uint64_t>(payload, 0x2222222222222222ULL);
    WriteWord<std::uint64_t>(payload, 4096ULL);

    EVENT_RECORD record{};
    record.UserData = payload.data();
    record.UserDataLength = static_cast<USHORT>(payload.size());
    record.EventHeader.EventDescriptor.Opcode = 0x20;

    etw_mlf::ParsedHeapEvent parsed;
    Assert(etw_mlf::ParseHeapEventPayload(&record, parsed), "alloc payload should parse");
    Assert(parsed.kind == etw_mlf::HeapEventKind::Alloc, "kind should be alloc");
    Assert(parsed.heapHandle == 0x1111111111111111ULL, "heap handle mismatch");
    Assert(parsed.address == 0x2222222222222222ULL, "allocation address mismatch");
    Assert(parsed.size == 4096ULL, "size mismatch");
}

void TestParseFree32Fallback()
{
    std::vector<std::uint8_t> payload;
    WriteWord<std::uint32_t>(payload, 0x11111111U);
    WriteWord<std::uint32_t>(payload, 0x22222222U);

    EVENT_RECORD record{};
    record.UserData = payload.data();
    record.UserDataLength = static_cast<USHORT>(payload.size());
    record.EventHeader.Flags = EVENT_HEADER_FLAG_32_BIT_HEADER;

    etw_mlf::ParsedHeapEvent parsed;
    Assert(etw_mlf::ParseHeapEventPayload(&record, parsed), "free fallback payload should parse");
    Assert(parsed.kind == etw_mlf::HeapEventKind::Free, "kind should infer free");
    Assert(parsed.heapHandle == 0x11111111ULL, "heap handle mismatch");
    Assert(parsed.address == 0x22222222ULL, "free address mismatch");
}

void TestTrackerAllocReallocFree()
{
    etw_mlf::AllocationTracker tracker;

    EVENT_RECORD record{};
    record.EventHeader.ThreadId = 77;
    record.EventHeader.TimeStamp.QuadPart = 12345;

    etw_mlf::ParsedHeapEvent alloc{};
    alloc.kind = etw_mlf::HeapEventKind::Alloc;
    alloc.heapHandle = 0xABCD;
    alloc.address = 0x1000;
    alloc.size = 32;
    tracker.Track(&record, alloc, std::vector<ULONG64>{0xAAA, 0xBBB});

    auto snap = tracker.Snapshot();
    Assert(snap.size() == 1, "alloc should add one record");
    Assert(snap.count(0x1000) == 1, "alloc record missing");

    etw_mlf::ParsedHeapEvent reallocEvent{};
    reallocEvent.kind = etw_mlf::HeapEventKind::Realloc;
    reallocEvent.heapHandle = 0xABCD;
    reallocEvent.oldAddress = 0x1000;
    reallocEvent.address = 0x2000;
    reallocEvent.size = 48;
    tracker.Track(&record, reallocEvent, std::vector<ULONG64>{0xCCC});

    snap = tracker.Snapshot();
    Assert(snap.size() == 1, "realloc should preserve one live record");
    Assert(snap.count(0x1000) == 0, "old realloc address should be removed");
    Assert(snap.count(0x2000) == 1, "new realloc address should exist");

    etw_mlf::ParsedHeapEvent freeEvent{};
    freeEvent.kind = etw_mlf::HeapEventKind::Free;
    freeEvent.address = 0x2000;
    tracker.Track(&record, freeEvent, {});

    snap = tracker.Snapshot();
    Assert(snap.empty(), "free should remove live record");
}

} // namespace

int main()
{
    TestParseAlloc64();
    TestParseFree32Fallback();
    TestTrackerAllocReallocFree();
    std::cout << "All tests passed." << std::endl;
    return 0;
}
