#include "uwupch.h"
#include "CrashReporter.h"
#include "BuildInfo.h"
#include <DbgHelp.h>

namespace UwU_Engine::CrashReporter
{
    namespace
    {
        // Resolve paths before an exception. Never acquire the logger's locks in the filter.
        std::string id;
        std::filesystem::path root, directory, dump, metadata, engineLog, clientLog, session, client;
        bool smoke = false;
        LONG reporting = 0;

        LONG WINAPI WriteReport(EXCEPTION_POINTERS* exception)
        {
            if (InterlockedExchange(&reporting, 1))
                return EXCEPTION_CONTINUE_SEARCH;

            SYSTEMTIME utc{};
            GetSystemTime(&utc);
            const DWORD thread = GetCurrentThreadId();
            CreateDirectoryW(root.c_str(), nullptr);
            if (!CreateDirectoryW(directory.c_str(), nullptr))
                return EXCEPTION_CONTINUE_SEARCH;

            CopyFileW(engineLog.c_str(), session.c_str(), TRUE);
            CopyFileW(clientLog.c_str(), client.c_str(), TRUE);
            HANDLE file = CreateFileW(metadata.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
            if (file != INVALID_HANDLE_VALUE)
            {
                char data[1024];
                int size = sprintf_s(data,
                    "{\"reportId\":\"%s\",\"buildId\":\"%s\",\"sha\":\"%s\","
                    "\"utc\":\"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ\","
                    "\"threadId\":%lu,\"exception\":\"0x%08lX\"}\n",
                    id.c_str(), UWU_BUILD_ID, UWU_BUILD_SHA, utc.wYear, utc.wMonth, utc.wDay,
                    utc.wHour, utc.wMinute, utc.wSecond, utc.wMilliseconds, thread,
                    exception->ExceptionRecord->ExceptionCode);
                DWORD written{};
                if (size > 0) WriteFile(file, data, size, &written, nullptr);
                CloseHandle(file);
            }

            file = CreateFileW(dump.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
            if (file == INVALID_HANDLE_VALUE) return EXCEPTION_CONTINUE_SEARCH;
            MINIDUMP_EXCEPTION_INFORMATION info{ thread, exception, FALSE };
            const BOOL saved = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(),
                file, MiniDumpNormal, &info, nullptr, nullptr);
            CloseHandle(file);
            if (!saved) DeleteFileW(dump.c_str());
            return saved ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
        }
    }

    void Install(int argc, char** argv)
    {
        for (int i = 1; i < argc; ++i)
            if (std::string_view(argv[i]) == "--smoke-test") smoke = true;

        FILETIME time{};
        GetSystemTimePreciseAsFileTime(&time);
        id = std::format("{:08x}{:08x}-{}", time.dwHighDateTime, time.dwLowDateTime, GetCurrentProcessId());
        const auto base = std::filesystem::current_path();
        root = base / "CrashReports";
        directory = root / id;
        metadata = directory / "report.json";
        dump = directory / "crash.dmp";
        engineLog = base / "LogsCache" / ("Engine-" + id + ".log");
        clientLog = base / "LogsCache" / ("Client-" + id + ".log");
        session = directory / "session.log";
        client = directory / "client.log";
        SetUnhandledExceptionFilter(WriteReport);
    }

    const char* SessionId() { return id.c_str(); }
    bool SmokeTest() { return smoke; }
}
