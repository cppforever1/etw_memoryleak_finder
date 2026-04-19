# ETW Memory Leak Finder

ETW Memory Leak Finder is a Windows C++ tool that starts a real-time ETW session, enables Heap Trace events, filters events to a target process, and requests callstack capture.

## Features

- Real-time ETW session and event consumption
- Heap Trace provider enablement
- Provider-side PID filter (`EVENT_FILTER_TYPE_PID`)
- Stack trace capture request (`EVENT_ENABLE_PROPERTY_STACK_TRACE`)
- Live allocation map (alloc/realloc tracked, free removes from map)
- Leak summary and per-allocation leak dump at shutdown
- Graceful shutdown on Ctrl+C

## Requirements

- Windows 10/11
- Administrator privileges (commonly required for ETW control operations)
- CMake 3.14+
- A C++20-capable compiler/toolset

## Build

From the repository root:

```powershell
cmake -S . -B build
cmake --build build --config Release
```

If you use a multi-config generator (Visual Studio), the executable is typically in:

```text
build/Release/etw_memory_leak_finder.exe
```

For single-config generators, it is typically in:

```text
build/etw_memory_leak_finder.exe
```

## Usage

You must pass exactly one target option:

- Attach to an existing process by PID
- Launch an executable and trace the created process

```powershell
etw_memory_leak_finder.exe -pid <processId>
etw_memory_leak_finder.exe -exe "<full_path_to_exe>"
etw_memory_leak_finder.exe -pid <processId> -log summary
etw_memory_leak_finder.exe -pid <processId> -log verbose
```

Examples:

```powershell
etw_memory_leak_finder.exe -pid 1234
etw_memory_leak_finder.exe -exe "C:\\Windows\\System32\\notepad.exe"
etw_memory_leak_finder.exe -pid 1234 -log summary
etw_memory_leak_finder.exe -pid 1234 -log verbose
```

`-log` controls runtime overhead versus detail:

- `summary` (default): logs tracked alloc/free/realloc events only.
- `verbose`: logs all matching ETW events plus per-event stack output.

Each run also writes logs to a new timestamped file under `logs/`, for example:

- `logs/etw_memory_leak_finder_20260419_154210.log`

Output includes ETW event header data (PID, TID, event id/opcode/version) and stack frames.
When matching PDBs are available for the target process/modules, each frame includes
`module!function_or_class::method` and source file/line information; otherwise raw addresses are shown.

When tracing stops (Ctrl+C) or the monitored process exits, the tool prints outstanding
tracked allocations as potential leaks via `spdlog`.

Press Ctrl+C to stop tracing.

## Tests

From the repository root:

```powershell
cmake -S . -B build
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
```

Current tests validate:

- Heap payload parsing (64-bit alloc and 32-bit free inference)
- Allocation tracking transitions (alloc -> realloc -> free)

## Troubleshooting

- `StartTraceW ... ACCESS_DENIED`:
	run the tool from an elevated terminal and ensure your account has ETW trace control rights.
- `OpenProcess ... failed`:
	the target may be protected or owned by another integrity level; run elevated.
- Stacks show only raw addresses:
	matching symbols/PDBs are unavailable for one or more modules.
- No events observed:
	verify the target PID is correct, alive, and performing heap activity.

## Known Limitations

- This tool tracks allocations observed by Heap Trace ETW events, not all possible memory sources.
- ETW event loss can occur under high load.
- Leak output represents outstanding tracked allocations at shutdown and may include false positives.
- Symbolization quality depends on available PDBs and module load visibility.

## Notes

- Stack frames fall back to raw addresses when symbols/PDBs are unavailable.
- In `-exe` mode, tracing stops automatically when the launched target process exits.
- In `-pid` mode, tracing stops when the attached process exits or when you press Ctrl+C.
- The program links against `advapi32` for ETW APIs.
- The program links against `dbghelp` for symbol resolution.
- Logging is provided by `spdlog`.
- Heap Trace provider GUID: `{E3D6D5F3-4B22-11D1-9B00-00A0C9062910}`.
