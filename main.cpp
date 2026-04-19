#include <Windows.h>
#include <evntrace.h>
#include <evntcons.h>

#include <spdlog/spdlog.h>
#include <spdlog/logger.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "allocation_tracker.h"
#include "cli_options.h"
#include "handle_raii.h"
#include "heap_event_parser.h"
#include "symbol_resolver.h"

namespace
{

constexpr GUID kHeapTraceProviderGuid = {
    0xe3d6d5f3,
    0x4b22,
    0x11d1,
    {0x9b, 0x00, 0x00, 0xa0, 0xc9, 0x06, 0x29, 0x10}};

std::wstring g_sessionName;
DWORD g_targetPid = 0;
std::atomic<bool> g_stopRequested{false};
etw_mlf::LogMode g_logMode = etw_mlf::LogMode::Summary;
etw_mlf::AllocationTracker g_tracker;
etw_mlf::SymbolResolver g_symbolResolver;

std::string BuildRunLogFilePath()
{
    using clock = std::chrono::system_clock;
    const auto now = clock::now();
    const std::time_t nowTime = clock::to_time_t(now);

    std::tm localTm{};
    localtime_s(&localTm, &nowTime);

    std::ostringstream filename;
    filename << "etw_memory_leak_finder_" << std::put_time(&localTm, "%Y%m%d_%H%M%S") << ".log";

    const std::filesystem::path logDir = std::filesystem::path("logs");
    std::filesystem::create_directories(logDir);
    return (logDir / filename.str()).string();
}

void ConfigureLogging()
{
    try
    {
        const std::string logFilePath = BuildRunLogFilePath();

        std::vector<spdlog::sink_ptr> sinks;
        sinks.push_back(std::make_shared<spdlog::sinks::stdout_color_sink_mt>());
        sinks.push_back(std::make_shared<spdlog::sinks::basic_file_sink_mt>(logFilePath, false));

        auto logger = std::make_shared<spdlog::logger>("etw_memory_leak_finder", sinks.begin(), sinks.end());
        spdlog::set_default_logger(logger);
        spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%^%l%$] %v");
        spdlog::set_level(spdlog::level::info);
        spdlog::info("Logging to file: {}", logFilePath);
    }
    catch (const spdlog::spdlog_ex &ex)
    {
        spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%^%l%$] %v");
        spdlog::set_level(spdlog::level::info);
        spdlog::warn("File logging unavailable, continuing with console logging only: {}", ex.what());
    }
    catch (const std::exception &ex)
    {
        spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%^%l%$] %v");
        spdlog::set_level(spdlog::level::info);
        spdlog::warn("File logging setup failed, continuing with console logging only: {}", ex.what());
    }
}

std::wstring BuildSessionName(DWORD pid)
{
    SYSTEMTIME st{};
    GetSystemTime(&st);

    std::wstringstream stream;
    stream
        << L"EtwHeapLeakFinder_"
        << pid
        << L"_"
        << st.wYear
        << st.wMonth
        << st.wDay
        << L"_"
        << st.wHour
        << st.wMinute
        << st.wSecond;
    return stream.str();
}

bool EnablePrivilege(const wchar_t *privilegeName)
{
    HANDLE tokenHandle = nullptr;
    if (!OpenProcessToken(
            GetCurrentProcess(),
            TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY,
            &tokenHandle))
    {
        return false;
    }

    LUID luid{};
    if (!LookupPrivilegeValueW(nullptr, privilegeName, &luid))
    {
        CloseHandle(tokenHandle);
        return false;
    }

    TOKEN_PRIVILEGES privileges{};
    privileges.PrivilegeCount = 1;
    privileges.Privileges[0].Luid = luid;
    privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;

    if (!AdjustTokenPrivileges(tokenHandle, FALSE, &privileges, sizeof(privileges), nullptr, nullptr))
    {
        CloseHandle(tokenHandle);
        return false;
    }

    const DWORD lastError = GetLastError();
    CloseHandle(tokenHandle);
    return lastError == ERROR_SUCCESS;
}

void ConfigureEtwPrivileges()
{
    if (!EnablePrivilege(L"SeSystemProfilePrivilege"))
    {
        spdlog::warn("Could not enable SeSystemProfilePrivilege. LastError={}", GetLastError());
    }

    if (!EnablePrivilege(L"SeDebugPrivilege"))
    {
        spdlog::warn("Could not enable SeDebugPrivilege. LastError={}", GetLastError());
    }
}

std::string FormatHexValue(ULONG64 value, int width)
{
    std::ostringstream out;
    out << "0x" << std::hex << std::setw(width) << std::setfill('0') << value
        << std::dec << std::setfill(' ');
    return out.str();
}

void PrintStackAddresses(const std::vector<ULONG64> &stack)
{
    if (stack.empty())
    {
        return;
    }

    std::ostringstream line;
    line << "Stack:";
    for (ULONG64 frame : stack)
    {
        line << " " << g_symbolResolver.FormatAddress(frame);
    }

    spdlog::info("{}", line.str());
}

bool StartTargetProcess(const std::wstring &exePath, PROCESS_INFORMATION &processInfo)
{
    const DWORD attr = GetFileAttributesW(exePath.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY) != 0)
    {
        return false;
    }

    STARTUPINFOW startupInfo{};
    startupInfo.cb = sizeof(startupInfo);
    ZeroMemory(&processInfo, sizeof(processInfo));

    std::wstring cmdLine = L"\"" + exePath + L"\"";
    return CreateProcessW(
               exePath.c_str(),
               cmdLine.data(),
               nullptr,
               nullptr,
               FALSE,
               0,
               nullptr,
               nullptr,
               &startupInfo,
               &processInfo) == TRUE;
}

class TraceSessionGuard
{
public:
    void Arm(TRACEHANDLE sessionHandle, const std::wstring &sessionName, EVENT_TRACE_PROPERTIES *props)
    {
        sessionHandle_ = sessionHandle;
        sessionName_ = sessionName;
        props_ = props;
    }

    void Stop()
    {
        if (sessionHandle_ == 0 || props_ == nullptr || sessionName_.empty())
        {
            return;
        }

        ControlTraceW(sessionHandle_, sessionName_.c_str(), props_, EVENT_TRACE_CONTROL_STOP);
        sessionHandle_ = 0;
        props_ = nullptr;
        sessionName_.clear();
    }

    ~TraceSessionGuard()
    {
        Stop();
    }

private:
    TRACEHANDLE sessionHandle_ = 0;
    std::wstring sessionName_;
    EVENT_TRACE_PROPERTIES *props_ = nullptr;
};

class ProcessTraceHandleGuard
{
public:
    void Arm(TRACEHANDLE traceHandle)
    {
        traceHandle_ = traceHandle;
    }

    ~ProcessTraceHandleGuard()
    {
        if (traceHandle_ != 0 && traceHandle_ != INVALID_PROCESSTRACE_HANDLE)
        {
            CloseTrace(traceHandle_);
        }
    }

private:
    TRACEHANDLE traceHandle_ = 0;
};

void RequestStopTraceSession()
{
    if (g_sessionName.empty())
    {
        return;
    }

    if (g_stopRequested.exchange(true))
    {
        return;
    }

    EVENT_TRACE_PROPERTIES props{};
    props.Wnode.BufferSize = sizeof(props);
    ControlTraceW(0, g_sessionName.c_str(), &props, EVENT_TRACE_CONTROL_STOP);
}

void WINAPI OnEventRecord(PEVENT_RECORD eventRecord)
{
    const EVENT_HEADER &header = eventRecord->EventHeader;
    if (g_targetPid != 0 && header.ProcessId != g_targetPid)
    {
        return;
    }

    etw_mlf::ParsedHeapEvent parsed;
    const bool parsedHeapEvent = etw_mlf::ParseHeapEventPayload(eventRecord, parsed);

    if (!parsedHeapEvent)
    {
        if (g_logMode == etw_mlf::LogMode::Verbose)
        {
            std::vector<ULONG64> stack;
            (void)etw_mlf::ReadStackAddressesFromExtendedData(eventRecord, stack);

            spdlog::info(
                "PID={} TID={} ID={} Opcode={} Version={}",
                header.ProcessId,
                header.ThreadId,
                header.EventDescriptor.Id,
                static_cast<unsigned>(header.EventDescriptor.Opcode),
                static_cast<unsigned>(header.EventDescriptor.Version));
            PrintStackAddresses(stack);
        }

        return;
    }

    std::vector<ULONG64> stack;
    (void)etw_mlf::ReadStackAddressesFromExtendedData(eventRecord, stack);

    if (g_logMode == etw_mlf::LogMode::Verbose)
    {
        g_tracker.Track(eventRecord, parsed, stack);
        spdlog::info(
            "tracked event={} pid={} tid={} heap={} addr={} old={} size={}",
            etw_mlf::ToString(parsed.kind),
            header.ProcessId,
            header.ThreadId,
            FormatHexValue(parsed.heapHandle, 16),
            FormatHexValue(parsed.address, 16),
            FormatHexValue(parsed.oldAddress, 16),
            parsed.size);
        PrintStackAddresses(stack);
        return;
    }

    g_tracker.Track(eventRecord, parsed, std::move(stack));
    spdlog::info(
        "tracked event={} pid={} tid={} addr={} size={}",
        etw_mlf::ToString(parsed.kind),
        header.ProcessId,
        header.ThreadId,
        FormatHexValue(parsed.address, 16),
        parsed.size);
}

BOOL WINAPI OnCtrlHandler(DWORD ctrlType)
{
    if (ctrlType == CTRL_C_EVENT || ctrlType == CTRL_CLOSE_EVENT || ctrlType == CTRL_BREAK_EVENT)
    {
        RequestStopTraceSession();
        return TRUE;
    }
    return FALSE;
}

DWORD WINAPI OnTargetExitStopTrace(LPVOID param)
{
    HANDLE targetHandle = static_cast<HANDLE>(param);
    if (targetHandle == nullptr || targetHandle == INVALID_HANDLE_VALUE)
    {
        return 0;
    }

    const DWORD waitResult = WaitForSingleObject(targetHandle, INFINITE);
    if (waitResult == WAIT_OBJECT_0)
    {
        spdlog::info("Target process exited. Stopping ETW session.");
        RequestStopTraceSession();
    }

    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    DWORD targetPid = 0;
    HANDLE monitorTargetHandle = nullptr;
    UniqueWinHandle openedTargetHandle;
    UniqueWinHandle launchedTargetHandle;
    UniqueWinHandle launchedTargetThread;
    UniqueWinHandle monitorThreadHandle;

    ConfigureLogging();
    ConfigureEtwPrivileges();

    etw_mlf::CliOptions options;
    if (!etw_mlf::ParseOptions(argc, argv, options))
    {
        spdlog::error("Usage: etw_memory_leak_finder -pid <processId> [-log summary|verbose]");
        spdlog::error("   or: etw_memory_leak_finder -exe \"<full_path_to_exe>\" [-log summary|verbose]");
        return 1;
    }

    g_logMode = options.logMode;

    PROCESS_INFORMATION launchedProcess{};
    if (options.hasPid)
    {
        targetPid = options.pid;
    }
    else
    {
        if (!StartTargetProcess(options.exePath, launchedProcess))
        {
            spdlog::error("Failed to start process from -exe. LastError={}", GetLastError());
            return 1;
        }

        launchedTargetHandle.reset(launchedProcess.hProcess);
        launchedTargetThread.reset(launchedProcess.hThread);
        targetPid = launchedProcess.dwProcessId;
        spdlog::info("Started target process with PID={}", targetPid);
    }

    g_targetPid = targetPid;
    HANDLE symbolProcessHandle = nullptr;

    if (launchedTargetHandle)
    {
        symbolProcessHandle = launchedTargetHandle.get();
        monitorTargetHandle = launchedTargetHandle.get();
    }
    else
    {
        openedTargetHandle.reset(OpenProcess(
            PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE,
            FALSE,
            targetPid));

        if (!openedTargetHandle)
        {
            spdlog::warn("OpenProcess for symbol resolution failed. LastError={}", GetLastError());
        }
        else
        {
            symbolProcessHandle = openedTargetHandle.get();
            monitorTargetHandle = openedTargetHandle.get();
        }
    }

    if (g_symbolResolver.Initialize(symbolProcessHandle))
    {
        spdlog::info("Symbol resolution enabled (PDBs will be used when available).");
    }
    else
    {
        spdlog::warn("Symbol resolution unavailable. Continuing with raw stack addresses.");
    }

    g_sessionName = BuildSessionName(targetPid);

    const size_t propsSize = sizeof(EVENT_TRACE_PROPERTIES) +
                             ((g_sessionName.size() + 1) * sizeof(wchar_t));
    auto propsBuffer = std::make_unique<std::uint8_t[]>(propsSize);
    ZeroMemory(propsBuffer.get(), propsSize);

    auto *traceProps = reinterpret_cast<EVENT_TRACE_PROPERTIES *>(propsBuffer.get());
    traceProps->Wnode.BufferSize = static_cast<ULONG>(propsSize);
    traceProps->Wnode.Flags = WNODE_FLAG_TRACED_GUID;
    traceProps->Wnode.ClientContext = 1;
    traceProps->LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
    traceProps->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);

    auto *loggerNamePtr = reinterpret_cast<wchar_t *>(
        propsBuffer.get() + traceProps->LoggerNameOffset);
    wcscpy_s(loggerNamePtr, g_sessionName.size() + 1, g_sessionName.c_str());

    TRACEHANDLE sessionHandle = 0;
    ULONG status = StartTraceW(&sessionHandle, g_sessionName.c_str(), traceProps);
    if (status != ERROR_SUCCESS)
    {
        if (status == ERROR_ACCESS_DENIED)
        {
            spdlog::error(
                "StartTraceW failed with ACCESS_DENIED. Run elevated (Administrator) and ensure ETW trace control rights are granted.");
        }
        spdlog::error("StartTraceW failed with status: {}", status);
        return 2;
    }

    TraceSessionGuard sessionGuard;
    sessionGuard.Arm(sessionHandle, g_sessionName, traceProps);

    ULONG pidFilterData = targetPid;
    EVENT_FILTER_DESCRIPTOR pidFilter{};
    pidFilter.Ptr = reinterpret_cast<ULONGLONG>(&pidFilterData);
    pidFilter.Size = sizeof(pidFilterData);
    pidFilter.Type = EVENT_FILTER_TYPE_PID;

    ENABLE_TRACE_PARAMETERS enableParams{};
    enableParams.Version = ENABLE_TRACE_PARAMETERS_VERSION_2;
    enableParams.EnableProperty = EVENT_ENABLE_PROPERTY_STACK_TRACE;
    enableParams.FilterDescCount = 1;
    enableParams.EnableFilterDesc = &pidFilter;

    status = EnableTraceEx2(
        sessionHandle,
        &kHeapTraceProviderGuid,
        EVENT_CONTROL_CODE_ENABLE_PROVIDER,
        TRACE_LEVEL_VERBOSE,
        0,
        0,
        0,
        &enableParams);

    if (status != ERROR_SUCCESS)
    {
        spdlog::error("EnableTraceEx2 failed with status: {}", status);
        return 3;
    }

    if (!SetConsoleCtrlHandler(OnCtrlHandler, TRUE))
    {
        spdlog::warn("SetConsoleCtrlHandler failed: {}", GetLastError());
    }

    EVENT_TRACE_LOGFILEW logFile{};
    logFile.LoggerName = const_cast<LPWSTR>(g_sessionName.c_str());
    logFile.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD;
    logFile.EventRecordCallback = OnEventRecord;

    TRACEHANDLE traceHandle = OpenTraceW(&logFile);
    if (traceHandle == INVALID_PROCESSTRACE_HANDLE)
    {
        spdlog::error("OpenTraceW failed: {}", GetLastError());
        return 4;
    }

    ProcessTraceHandleGuard traceGuard;
    traceGuard.Arm(traceHandle);

    spdlog::info("Listening for heap ETW events (PID={}) with callstacks...", targetPid);
    spdlog::info("Logging mode: {}", g_logMode == etw_mlf::LogMode::Verbose ? "verbose" : "summary");
    spdlog::info("Press Ctrl+C to stop.");

    if (monitorTargetHandle != nullptr && monitorTargetHandle != INVALID_HANDLE_VALUE)
    {
        monitorThreadHandle.reset(CreateThread(
            nullptr,
            0,
            OnTargetExitStopTrace,
            monitorTargetHandle,
            0,
            nullptr));
        if (!monitorThreadHandle)
        {
            spdlog::warn("Failed to create target monitor thread. LastError={}", GetLastError());
        }
    }

    status = ProcessTrace(&traceHandle, 1, nullptr, nullptr);
    if (status != ERROR_SUCCESS && status != ERROR_CANCELLED)
    {
        spdlog::error("ProcessTrace failed with status: {}", status);
    }

    g_stopRequested.store(true);

    if (monitorThreadHandle)
    {
        WaitForSingleObject(monitorThreadHandle.get(), 1000);
    }

    etw_mlf::DumpDetectedLeaks(
        g_tracker,
        g_targetPid,
        [](ULONG64 address)
        {
            return g_symbolResolver.FormatAddress(address);
        },
        [](ULONG64 value, int width)
        {
            return FormatHexValue(value, width);
        });

    g_symbolResolver.Cleanup();

    return 0;
}
