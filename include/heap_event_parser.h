#pragma once

#include <Windows.h>
#include <evntcons.h>

#include <string>
#include <vector>

namespace etw_mlf
{

enum class HeapEventKind
{
    Unknown,
    Alloc,
    Realloc,
    Free,
};

struct ParsedHeapEvent
{
    HeapEventKind kind = HeapEventKind::Unknown;
    ULONG64 heapHandle = 0;
    ULONG64 address = 0;
    ULONG64 oldAddress = 0;
    ULONG64 size = 0;
};

bool ParseHeapEventPayload(const EVENT_RECORD *eventRecord, ParsedHeapEvent &parsed);
bool ReadStackAddressesFromExtendedData(const EVENT_RECORD *eventRecord, std::vector<ULONG64> &stackOut);
const char *ToString(HeapEventKind kind);

} // namespace etw_mlf
