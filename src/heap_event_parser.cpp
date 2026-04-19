#include "heap_event_parser.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace etw_mlf
{

namespace
{

HeapEventKind GuessHeapEventKindByDescriptor(const EVENT_DESCRIPTOR &descriptor)
{
    const UCHAR opcode = descriptor.Opcode;
    const USHORT id = descriptor.Id;

    if (opcode == 0x20 || id == 0x20)
    {
        return HeapEventKind::Alloc;
    }

    if (opcode == 0x21 || id == 0x21)
    {
        return HeapEventKind::Realloc;
    }

    if (opcode == 0x22 || id == 0x22)
    {
        return HeapEventKind::Free;
    }

    return HeapEventKind::Unknown;
}

bool ReadPointerValue(
    const std::uint8_t *data,
    size_t dataLength,
    size_t ptrSize,
    size_t index,
    ULONG64 &valueOut)
{
    const size_t offset = index * ptrSize;
    if (offset + ptrSize > dataLength)
    {
        return false;
    }

    if (ptrSize == sizeof(std::uint32_t))
    {
        std::uint32_t v = 0;
        std::memcpy(&v, data + offset, sizeof(v));
        valueOut = static_cast<ULONG64>(v);
        return true;
    }

    if (ptrSize == sizeof(std::uint64_t))
    {
        std::uint64_t v = 0;
        std::memcpy(&v, data + offset, sizeof(v));
        valueOut = static_cast<ULONG64>(v);
        return true;
    }

    return false;
}

} // namespace

bool ParseHeapEventPayload(const EVENT_RECORD *eventRecord, ParsedHeapEvent &parsed)
{
    parsed = {};

    const auto *bytes = static_cast<const std::uint8_t *>(eventRecord->UserData);
    const size_t dataLength = static_cast<size_t>(eventRecord->UserDataLength);
    if (bytes == nullptr || dataLength == 0)
    {
        return false;
    }

    const bool is32BitEvent =
        (eventRecord->EventHeader.Flags & EVENT_HEADER_FLAG_32_BIT_HEADER) != 0;
    const size_t ptrSize = is32BitEvent ? sizeof(std::uint32_t) : sizeof(std::uint64_t);
    if (dataLength < (2 * ptrSize))
    {
        return false;
    }

    const size_t pointerWords = dataLength / ptrSize;
    parsed.kind = GuessHeapEventKindByDescriptor(eventRecord->EventHeader.EventDescriptor);

    if (parsed.kind == HeapEventKind::Unknown)
    {
        if (pointerWords >= 4)
        {
            parsed.kind = HeapEventKind::Realloc;
        }
        else if (pointerWords == 3)
        {
            parsed.kind = HeapEventKind::Alloc;
        }
        else if (pointerWords == 2)
        {
            parsed.kind = HeapEventKind::Free;
        }
    }

    if (!ReadPointerValue(bytes, dataLength, ptrSize, 0, parsed.heapHandle))
    {
        return false;
    }

    if (parsed.kind == HeapEventKind::Alloc)
    {
        if (!ReadPointerValue(bytes, dataLength, ptrSize, 1, parsed.address))
        {
            return false;
        }
        (void)ReadPointerValue(bytes, dataLength, ptrSize, 2, parsed.size);
        return parsed.address != 0;
    }

    if (parsed.kind == HeapEventKind::Free)
    {
        if (!ReadPointerValue(bytes, dataLength, ptrSize, 1, parsed.address))
        {
            return false;
        }
        return parsed.address != 0;
    }

    if (parsed.kind == HeapEventKind::Realloc)
    {
        if (!ReadPointerValue(bytes, dataLength, ptrSize, 1, parsed.oldAddress) ||
            !ReadPointerValue(bytes, dataLength, ptrSize, 2, parsed.address))
        {
            return false;
        }
        (void)ReadPointerValue(bytes, dataLength, ptrSize, 3, parsed.size);
        return parsed.address != 0 || parsed.oldAddress != 0;
    }

    return false;
}

bool ReadStackAddressesFromExtendedData(const EVENT_RECORD *eventRecord, std::vector<ULONG64> &stackOut)
{
    stackOut.clear();

    for (USHORT i = 0; i < eventRecord->ExtendedDataCount; ++i)
    {
        const EVENT_HEADER_EXTENDED_DATA_ITEM &item = eventRecord->ExtendedData[i];

        if (item.ExtType == EVENT_HEADER_EXT_TYPE_STACK_TRACE64)
        {
            const auto *stack64 =
                reinterpret_cast<const EVENT_EXTENDED_ITEM_STACK_TRACE64 *>(item.DataPtr);
            const size_t headerSize = offsetof(EVENT_EXTENDED_ITEM_STACK_TRACE64, Address);
            const size_t addressCount =
                (item.DataSize > headerSize)
                    ? (item.DataSize - headerSize) / sizeof(ULONGLONG)
                    : 0;

            stackOut.reserve(addressCount);
            for (size_t idx = 0; idx < addressCount; ++idx)
            {
                stackOut.push_back(stack64->Address[idx]);
            }
            return !stackOut.empty();
        }

        if (item.ExtType == EVENT_HEADER_EXT_TYPE_STACK_TRACE32)
        {
            const auto *stack32 =
                reinterpret_cast<const EVENT_EXTENDED_ITEM_STACK_TRACE32 *>(item.DataPtr);
            const size_t headerSize = offsetof(EVENT_EXTENDED_ITEM_STACK_TRACE32, Address);
            const size_t addressCount =
                (item.DataSize > headerSize) ? (item.DataSize - headerSize) / sizeof(ULONG) : 0;

            stackOut.reserve(addressCount);
            for (size_t idx = 0; idx < addressCount; ++idx)
            {
                stackOut.push_back(static_cast<ULONG64>(stack32->Address[idx]));
            }
            return !stackOut.empty();
        }
    }

    return false;
}

const char *ToString(HeapEventKind kind)
{
    switch (kind)
    {
    case HeapEventKind::Alloc:
        return "alloc";
    case HeapEventKind::Realloc:
        return "realloc";
    case HeapEventKind::Free:
        return "free";
    default:
        return "unknown";
    }
}

} // namespace etw_mlf
