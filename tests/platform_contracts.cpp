#include "linux_port/windows.h"
#include "linux_port/crash.h"
#include "linux_port/io.h"
#include "linux_port/user_paths.h"
#include <shlobj.h>
#include <mmsystem.h>
#include <rpc.h>
#include <pwd.h>
#include <ctime>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <csignal>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

namespace
{
    int failures = 0;
    void Check(bool condition, const char* name)
    {
        if (!condition) { std::fprintf(stderr, "%s\n", name); ++failures; }
    }
    struct Work { HANDLE event; std::atomic<int> entered{0}, completed{0}; };
    DWORD WINAPI Waiter(void* argument)
    {
        auto& work = *static_cast<Work*>(argument);
        work.entered.fetch_add(1);
        if (WaitForSingleObject(work.event, 5000) == WAIT_OBJECT_0) work.completed.fetch_add(1);
        return 0;
    }
    struct TlsWork { DWORD slot; void* value; bool isolated = false; };
    DWORD WINAPI CheckTls(void* argument)
    {
        auto& work = *static_cast<TlsWork*>(argument);
        work.isolated = TlsGetValue(work.slot) == nullptr;
        TlsSetValue(work.slot, work.value);
        return 0;
    }
    void EventAndThreadFixtures()
    {
        HANDLE pair[] = {CreateEventA(nullptr, FALSE, TRUE, nullptr), CreateEventA(nullptr, FALSE, FALSE, nullptr)};
        Check(WaitForMultipleObjects(2, pair, TRUE, 0) == WAIT_TIMEOUT, "WaitAll with one missing signal");
        Check(WaitForSingleObject(pair[0], 0) == WAIT_OBJECT_0, "failed WaitAll must not consume auto-reset signal");
        SetEvent(pair[0]); SetEvent(pair[1]);
        Check(WaitForMultipleObjects(2, pair, TRUE, 0) == WAIT_OBJECT_0, "WaitAll ready pair");
        Check(WaitForMultipleObjects(2, pair, FALSE, 0) == WAIT_TIMEOUT, "successful WaitAll consumes both signals");
        SetEvent(pair[1]);
        Check(WaitForMultipleObjects(2, pair, FALSE, 0) == WAIT_OBJECT_0 + 1, "WaitAny returns signalled index");
        CloseHandle(pair[0]); CloseHandle(pair[1]);

        Work work{CreateEventA(nullptr, FALSE, FALSE, nullptr)};
        DWORD id = 0;
        HANDLE first = CreateThread(nullptr, 0, Waiter, &work, CREATE_SUSPENDED, &id);
        Check(first != nullptr && work.entered.load() == 0, "suspended thread must not execute callback");
        Check(WaitForSingleObject(first, 0) == WAIT_TIMEOUT, "suspended thread has not completed");
        Check(ResumeThread(first) == 1, "ResumeThread returns previous suspend count");
        HANDLE second = CreateThread(nullptr, 0, Waiter, &work, 0, nullptr);
        for (int i = 0; i < 1000 && work.entered.load() != 2; ++i) Sleep(1);
        Check(work.entered.load() == 2, "both waiters started");
        SetEvent(work.event);
        for (int i = 0; i < 1000 && work.completed.load() != 1; ++i) Sleep(1);
        Sleep(10);
        Check(work.completed.load() == 1, "one auto-reset signal releases exactly one waiter");
        SetEvent(work.event);
        HANDLE threads[] = {first, second};
        Check(WaitForMultipleObjects(2, threads, TRUE, 5000) == WAIT_OBJECT_0, "thread completion wait");
        Check(work.completed.load() == 2, "second signal releases remaining waiter");
        CloseHandle(first); CloseHandle(second); CloseHandle(work.event);

        HANDLE cancelled = CreateThread(nullptr, 0, Waiter, &work, CREATE_SUSPENDED, nullptr);
        Check(CloseHandle(cancelled), "close never-started thread without leaking its context");
        const auto invalid = reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(0x1234));
        Check(WaitForSingleObject(invalid, 0) == WAIT_FAILED && GetLastError() == 6, "invalid wait handle fails with error");
    }
    void MutexAndTlsFixtures()
    {
        HANDLE mutex = CreateMutexA(nullptr, FALSE, nullptr);
        Check(mutex != nullptr, "create mutex");
        Check(WaitForSingleObject(mutex, 0) == WAIT_OBJECT_0, "acquire mutex");
        Check(WaitForSingleObject(mutex, 0) == WAIT_OBJECT_0, "recursive mutex acquire");
        Check(ReleaseMutex(mutex) && ReleaseMutex(mutex), "recursive mutex release");
        Check(CloseHandle(mutex), "close mutex through common CloseHandle");
        const DWORD slot = TlsAlloc();
        int mainValue = 1, threadValue = 2;
        Check(slot != 0xffffffffu && TlsSetValue(slot, &mainValue), "allocate/set TLS");
        TlsWork work{slot, &threadValue};
        HANDLE thread = CreateThread(nullptr, 0, CheckTls, &work, 0, nullptr);
        Check(WaitForSingleObject(thread, 5000) == WAIT_OBJECT_0, "TLS worker completes");
        Check(work.isolated && TlsGetValue(slot) == &mainValue, "TLS values are isolated per thread");
        CloseHandle(thread); TlsFree(slot);
    }
    void MemoryFixtures()
    {
        const auto page = static_cast<SIZE_T>(::sysconf(_SC_PAGESIZE));
        auto* base = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE, PAGE_READWRITE));
        Check(base != nullptr, "reserve virtual region");
        if (!base) return;
        void* address = base + page;
        Check(VirtualAlloc(address, page, MEM_COMMIT, PAGE_READWRITE) == address, "commit reserved second page");
        base[page] = 42;
        Check(base[page] == 42, "committed memory is writable");
        Check(VirtualFree(address, page, 0x4000), "decommit page");
        Check(VirtualAlloc(address, page, MEM_COMMIT, PAGE_READWRITE) == address && base[page] == 0, "recommit clears contents");
        Check(VirtualFree(base, 0, MEM_RELEASE), "release region");
        Check(!VirtualFree(base, 0, MEM_RELEASE), "double release is rejected");
    }
    void SettingsFixtures()
    {
        char path[] = "/tmp/freelancer-settings-XXXXXX";
        char* directory = ::mkdtemp(path);
        Check(directory != nullptr, "isolated settings directory");
        if (!directory) return;
        ::setenv("XDG_CONFIG_HOME", directory, 1);
        HKEY key = nullptr;
        Check(RegCreateKeyExA(HKEY_CURRENT_USER, "Software\\Freelancer", 0, nullptr, 0,
                             0, nullptr, &key, nullptr) == ERROR_SUCCESS, "create settings key");
        const DWORD first = 100, second = 200, replacement = 300;
        Check(RegSetValueExA(key, "first", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&first), 4) == ERROR_SUCCESS,
              "persist first typed setting");
        Check(RegSetValueExA(key, "second", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&second), 4) == ERROR_SUCCESS,
              "persist second typed setting");
        RegSetValueExA(key, "first", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&replacement), 4);
        DWORD value = 0, type = 0, bytes = sizeof(value);
        Check(RegQueryValueExA(key, "second", nullptr, &type, reinterpret_cast<BYTE*>(&value), &bytes) == ERROR_SUCCESS &&
              value == second && type == REG_DWORD, "updating one setting preserves another");
        RegCloseKey(key);
        std::filesystem::remove_all(directory);
    }
    void CrashFixture()
    {
        int descriptors[2];
        if (::pipe(descriptors) != 0) { Check(false, "crash fixture pipe"); return; }
        const auto child = ::fork();
        if (child == 0)
        {
            ::close(descriptors[0]);
            ::dup2(descriptors[1], STDERR_FILENO);
            ::close(descriptors[1]);
            struct rlimit limit{0, 0};
            ::setrlimit(RLIMIT_CORE, &limit);
            if (!fl_port::install_crash_handlers()) ::_exit(98);
            ::raise(SIGABRT);
            ::_exit(99);
        }
        ::close(descriptors[1]);
        if (child < 0) { ::close(descriptors[0]); Check(false, "crash fixture fork"); return; }
        char message[256]{};
        const auto bytes = ::read(descriptors[0], message, sizeof(message) - 1);
        ::close(descriptors[0]);
        int status = 0;
        ::waitpid(child, &status, 0);
        Check(bytes > 0 && std::strstr(message, "fatal native signal"), "native crash diagnostic");
        Check(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT, "native crash stays fatal");
    }
    void FileCreationFixtures()
    {
        char path[] = "/tmp/freelancer-files-XXXXXX";
        char* directory = ::mkdtemp(path);
        Check(directory != nullptr, "isolated file directory");
        if (!directory) return;
        const auto file = std::filesystem::path(directory) / "Created.INI";
        const auto missing = std::filesystem::path(directory) / "created.ini";
        GetFileAttributesA(missing.c_str()); // populate the case-lookup cache before creation
        HANDLE output = CreateFileA(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, 1, 0, nullptr);
        Check(output != INVALID_HANDLE_VALUE, "CREATE_NEW creates missing file");
        DWORD written = 0;
        Check(WriteFile(output, "test", 4, &written, nullptr) && written == 4, "write fixture payload");
        HANDLE shared = CreateFileA(file.c_str(), GENERIC_READ, 3, nullptr, 3, 0, nullptr);
        Check(shared == INVALID_HANDLE_VALUE && GetLastError() == 32, "reject sharing violation");
        CloseHandle(output);
        Check(CreateFileA(file.c_str(), GENERIC_WRITE, 3, nullptr, 1, 0, nullptr) == INVALID_HANDLE_VALUE,
              "CREATE_NEW rejects existing file");
        HANDLE input = CreateFileA(missing.c_str(), GENERIC_READ, 3, nullptr, 3, 0, nullptr);
        Check(input != INVALID_HANDLE_VALUE && GetFileSize(input, nullptr) == 4,
              "new file is found without stale case cache");
        CloseHandle(input);
        HANDLE truncated = CreateFileA(file.c_str(), GENERIC_WRITE, 3, nullptr, 5, 0, nullptr);
        Check(truncated != INVALID_HANDLE_VALUE && GetFileSize(truncated, nullptr) == 0, "TRUNCATE_EXISTING clears file");
        CloseHandle(truncated);
        const auto sparsePath = std::filesystem::path(directory) / "large.bin";
        HANDLE sparse = CreateFileA(sparsePath.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
                                    nullptr, CREATE_NEW, 0, nullptr);
        Check(sparse != INVALID_HANDLE_VALUE, "create sparse file");
        if (sparse != INVALID_HANDLE_VALUE)
        {
            LONG offsetHigh = 1;
            Check(SetFilePointer(sparse, 0, &offsetHigh, FILE_BEGIN) == 0 && offsetHigh == 1,
                  "seek preserves an offset at 4 GiB");
            const char marker = 'F';
            Check(WriteFile(sparse, &marker, 1, &written, nullptr) && written == 1,
                  "write sparse file tail");
            DWORD sizeHigh = 0;
            Check(GetFileSize(sparse, &sizeHigh) == 1 && sizeHigh == 1,
                  "file size preserves both words");
            HANDLE mapping = CreateFileMappingA(sparse, nullptr, PAGE_READONLY, 0, 0, nullptr);
            Check(mapping != nullptr, "create mapping for large file");
            if (mapping != nullptr)
            {
                const auto* tail = static_cast<const char*>(MapViewOfFile(mapping, FILE_MAP_READ, 1, 0, 0));
                Check(tail != nullptr && *tail == marker, "map the one-byte tail above 4 GiB");
                if (tail != nullptr) UnmapViewOfFile(tail);
                void* pastEnd = MapViewOfFile(mapping, FILE_MAP_READ, 1, 0, 2);
                Check(pastEnd == nullptr, "reject a view crossing the mapping end");
                if (pastEnd != nullptr) UnmapViewOfFile(pastEnd);
                if (sizeof(size_t) == sizeof(DWORD))
                {
                    void* tooLarge = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
                    Check(tooLarge == nullptr, "reject a complete view larger than size_t");
                    if (tooLarge != nullptr) UnmapViewOfFile(tooLarge);
                }
                CloseHandle(mapping);
            }
            CloseHandle(sparse);
        }
        std::filesystem::create_directory(std::filesystem::path(directory) / "Mixed");
        const std::string crtPath = std::string(directory) + "\\mixed\\New.DAT";
        FILE* crt = nullptr;
        Check(fopen_s(&crt, crtPath.c_str(), "wb") == 0 && crt, "CRT creates in a case-resolved parent");
        if (!crt) { std::filesystem::remove_all(directory); return; }
        Check(std::fwrite("saved", 1, 5, crt) == 5 && std::fclose(crt) == 0, "CRT writes real file");
        const std::string readPath = std::string(directory) + "\\MIXED\\new.dat";
        Check(fopen_s(&crt, readPath.c_str(), "rb") == 0 && crt, "CRT reads case-insensitive backslash path");
        if (!crt) { std::filesystem::remove_all(directory); return; }
        char payload[6]{};
        Check(std::fread(payload, 1, 5, crt) == 5 && std::strcmp(payload, "saved") == 0,
              "CRT read payload");
        std::fclose(crt);
        const std::string pattern = std::string(directory) + "\\MIXED\\*.dat";
        _finddata_t find{};
        const intptr_t cursor = _findfirst(pattern.c_str(), &find);
        Check(cursor != -1 && std::strcmp(find.name, "New.DAT") == 0 && find.size == 5 &&
              !(find.attrib & _A_SUBDIR), "CRT wildcard enumerates real file metadata");
        if (cursor != -1) {
            Check(_findnext(cursor, &find) == -1 && errno == ENOENT, "CRT enumeration end");
            Check(_findclose(cursor) == 0, "CRT closes search cursor");
            Check(_findnext(cursor, &find) == -1 && errno == EINVAL, "CRT rejects closed search cursor");
        }
        const std::string directoryPattern = std::string(directory) + "\\mixed";
        const intptr_t dirCursor = _findfirst(directoryPattern.c_str(), &find);
        Check(dirCursor != -1 && (find.attrib & _A_SUBDIR), "CRT distinguishes account subdirectories");
        if (dirCursor != -1) _findclose(dirCursor);
        Check(_unlink(readPath.c_str()) == 0, "CRT deletes through the same path resolver");
        Check(fopen_s(&crt, readPath.c_str(), "rb") == ENOENT && !crt,
              "deleted CRT file is not resurrected by path cache");
        Check(fopen_s(&crt, readPath.c_str(), nullptr) == EINVAL && !crt,
              "invalid CRT mode clears output");
        Check(_rmdir(directoryPattern.c_str()) == 0, "CRT removes empty case-resolved directory");
        char copied[4] = {'x', 'x', 'x', 'x'};
        Check(strcpy_s(copied, "abc") == 0 && std::strcmp(copied, "abc") == 0,
              "bounded string copy exact fit");
        Check(strcpy_s(copied, "abcd") == ERANGE && copied[0] == 0,
              "bounded string copy rejects overflow");
        const auto sourcePath = std::filesystem::path(directory) / "Source.FL";
        const auto targetPath = std::filesystem::path(directory) / "AutoSave.FL";
        std::string saveData(150003, 's');
        saveData.front() = 'a'; saveData.back() = 'z';
        { std::ofstream save(sourcePath, std::ios::binary); save.write(saveData.data(), saveData.size()); }
        const std::string copySource = std::string(directory) + "\\source.fl";
        const std::string copyTarget = std::string(directory) + "\\AutoSave.FL";
        Check(CopyFileA(copySource.c_str(), copyTarget.c_str(), TRUE), "real save copy across multiple chunks");
        std::string saved(saveData.size(), 0);
        { std::ifstream save(targetPath, std::ios::binary); save.read(saved.data(), saved.size()); }
        Check(saved == saveData, "save copy preserves all binary bytes");
        Check(!CopyFileA(copySource.c_str(), copyTarget.c_str(), TRUE) && GetLastError() == 80,
              "copy can reject an existing destination");
        { std::ofstream save(sourcePath, std::ios::binary); save << "new"; }
        Check(CopyFileA(copySource.c_str(), copyTarget.c_str(), FALSE) &&
              std::filesystem::file_size(targetPath) == 3, "overwrite truncates the previous save tail");
        const auto aliasPath = std::filesystem::path(directory) / "Alias.FL";
        std::filesystem::create_hard_link(sourcePath, aliasPath);
        Check(!CopyFileA(copySource.c_str(), aliasPath.c_str(), FALSE) &&
              std::filesystem::file_size(sourcePath) == 3, "copy never truncates a hard-linked source");
        Check(!CopyFileA(copySource.c_str(), sourcePath.c_str(), FALSE) &&
              std::filesystem::file_size(sourcePath) == 3, "copy never truncates itself");
        HANDLE locked = CreateFileA(copyTarget.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        Check(locked != INVALID_HANDLE_VALUE && !CopyFileA(copySource.c_str(), copyTarget.c_str(), FALSE) &&
              GetLastError() == 32, "copy honors destination sharing restrictions");
        if (locked != INVALID_HANDLE_VALUE) CloseHandle(locked);
        const FILETIME early{0xffffffffu, 1}, late{0, 2};
        Check(CompareFileTime(&early, &late) < 0 && CompareFileTime(&late, &early) > 0 &&
              CompareFileTime(&early, &early) == 0, "FILETIME comparison spans the low-word boundary");
        const char* previousState = std::getenv("XDG_STATE_HOME");
        const char* previousData = std::getenv("XDG_DATA_HOME");
        const bool hadState = previousState != nullptr, hadData = previousData != nullptr;
        const std::string savedState = previousState ? previousState : "";
        const std::string savedData = previousData ? previousData : "";
        const std::string stateHome = std::string(directory) + "/State";
        const std::string dataHome = std::string(directory) + "/Data";
        setenv("XDG_STATE_HOME", stateHome.c_str(), 1);
        setenv("XDG_DATA_HOME", dataHome.c_str(), 1);
        char userPath[260];
        Check(fl_port::user_data_path(userPath, sizeof(userPath)) &&
              userPath == stateHome + "/freelancer" && std::filesystem::is_directory(userPath),
              "actual game save directory uses XDG state and is created");
        Check(fl_port::user_local_data_path(userPath, sizeof(userPath)) &&
              userPath == dataHome + "/freelancer", "local game data uses XDG data");
        Check(fl_port::screenshot_path(userPath, sizeof(userPath)) &&
              userPath == dataHome + "/freelancer/screenshots" && std::filesystem::is_directory(userPath),
              "actual screenshot directory is created");
        char tiny[2] = {'x', 'x'};
        Check(!fl_port::user_data_path(tiny, sizeof(tiny)) && tiny[0] == 0 && tiny[1] == 'x',
              "native game path capacity guard");
        if (hadState) setenv("XDG_STATE_HOME", savedState.c_str(), 1); else unsetenv("XDG_STATE_HOME");
        if (hadData) setenv("XDG_DATA_HOME", savedData.c_str(), 1); else unsetenv("XDG_DATA_HOME");
        std::filesystem::remove_all(directory);
    }
}

int main()
{
    char name[4096];
    DWORD nameSize = sizeof(name);
    Check(GetUserNameA(name, &nameSize) && nameSize == std::strlen(name) + 1,
          "effective native user and terminator-inclusive length");
    const passwd* currentUser = getpwuid(geteuid());
    Check(currentUser && std::strcmp(name, currentUser->pw_name) == 0,
          "username matches effective POSIX identity");
    char guard = 'x';
    DWORD shortSize = 1;
    Check(!GetUserNameA(&guard, &shortSize) && GetLastError() == 122 &&
          guard == 'x' && shortSize == nameSize, "username short buffer remains untouched");
    Check(!GetUserNameA(name, nullptr) && GetLastError() == 87, "username invalid size pointer");
    SYSTEMTIME epoch{1970, 1, 4, 1, 0, 0, 0, 0};
    FILETIME stamp{};
    Check(SystemTimeToFileTime(&epoch, &stamp) &&
          ((std::uint64_t(stamp.dwHighDateTime) << 32) | stamp.dwLowDateTime) == 116444736000000000ULL,
          "calendar conversion uses the Windows 1601 epoch");
    SYSTEMTIME invalid = epoch;
    invalid.wMonth = 13;
    Check(!SystemTimeToFileTime(&invalid, &stamp), "invalid calendar month rejected");
    invalid = {1900, 2, 0, 29, 0, 0, 0, 0};
    Check(!SystemTimeToFileTime(&invalid, &stamp), "century without leap day rejected");
    SYSTEMTIME leapDay{2400, 2, 0, 29, 0, 0, 0, 123};
    Check(SystemTimeToFileTime(&leapDay, &stamp), "leap day beyond i686 time_t range");
    const std::uint64_t leapTicks = (std::uint64_t(stamp.dwHighDateTime) << 32) | stamp.dwLowDateTime;
    leapDay.wMonth = 3; leapDay.wDay = 1;
    Check(SystemTimeToFileTime(&leapDay, &stamp) &&
          ((std::uint64_t(stamp.dwHighDateTime) << 32) | stamp.dwLowDateTime) - leapTicks == 864000000000ULL,
          "Gregorian leap-day boundary with milliseconds");
    SYSTEMTIME windowsEpoch{1601, 1, 0, 1, 0, 0, 0, 0};
    Check(SystemTimeToFileTime(&windowsEpoch, &stamp) && !stamp.dwHighDateTime && !stamp.dwLowDateTime,
          "Windows epoch is exactly zero");
    SYSTEMTIME restored{};
    Check(FileTimeToSystemTime(&stamp, &restored) && restored.wYear == 1601 &&
          restored.wMonth == 1 && restored.wDay == 1 && restored.wDayOfWeek == 1,
          "inverse Windows epoch and weekday");
    Check(SystemTimeToFileTime(&leapDay, &stamp) && FileTimeToSystemTime(&stamp, &restored) &&
          restored.wYear == 2400 && restored.wMonth == 3 && restored.wDay == 1 &&
          restored.wMilliseconds == 123, "post-2038 inverse Gregorian conversion");
    const FILETIME overflow{0xffffffffu, 0xffffffffu};
    Check(!FileTimeToSystemTime(&overflow, &restored), "out-of-range file timestamp rejected");
    restored.wHour = 7; restored.wMinute = 8; restored.wSecond = 9;
    char clockText[16];
    Check(GetTimeFormatA(0x400, 0xe, &restored, nullptr, clockText, sizeof(clockText)) == 6 &&
          std::strcmp(clockText, "07:08") == 0, "actual 24-hour save time formatting");
    Check(GetTimeFormatA(0x400, 0xe, &restored, nullptr, nullptr, 0) == 6,
          "time formatting size includes terminator");
    clockText[0] = 'x';
    Check(!GetTimeFormatA(0x400, 0xe, &restored, nullptr, clockText, 2) &&
          GetLastError() == 122 && clockText[0] == 'x', "time formatting short buffer guard");
    Check(GetDateFormatA(0x400, 1, &restored, nullptr, clockText, sizeof(clockText)) > 1 &&
          clockText[0] != 0, "actual native short date formatting");
    SYSTEMTIME utc{}, local{};
    GetSystemTime(&utc);
    GetLocalTime(&local);
    Check(utc.wYear >= 2026 && utc.wMonth >= 1 && utc.wMonth <= 12 &&
          utc.wMilliseconds < 1000 && local.wYear >= 2026, "actual UTC/local clocks");
    Check(SystemTimeToFileTime(&utc, &stamp), "current UTC calendar conversion");
    const std::int64_t utcSeconds = static_cast<std::int64_t>(
        ((std::uint64_t(stamp.dwHighDateTime) << 32) | stamp.dwLowDateTime) / 10000000) - 11644473600LL;
    Check(std::abs(utcSeconds - static_cast<std::int64_t>(std::time(nullptr))) <= 2,
          "UTC clock agrees with independent POSIX wall clock");
    char accountPath[64];
    Check(_makepath_s(accountPath, nullptr, "Accts", "accounts", "cfg") == 0 &&
          std::strcmp(accountPath, "Accts\\accounts.cfg") == 0, "secure account path assembly");
    Check(_makepath_s(accountPath, "C", "data/", "save", ".fl") == 0 &&
          std::strcmp(accountPath, "C:data/save.fl") == 0, "drive colon and explicit extension");
    char smallPath[4] = {'x', 'x', 'x', 'x'};
    Check(_makepath_s(smallPath, nullptr, nullptr, "long", nullptr) == ERANGE &&
          smallPath[0] == 0 && smallPath[1] == 'x', "secure path overflow clears without overrunning");
    static_assert(sizeof(WAVEFORMATEX) == 18 && offsetof(WAVEFORMATEX, cbSize) == 16,
                  "binary format descriptor");
    UUID first{}, second{};
    Check(UuidCreate(nullptr) == RPC_S_INVALID_ARG, "UUID invalid parameter");
    Check(UuidCreate(&first) == RPC_S_OK && UuidCreate(&second) == RPC_S_OK,
          "native UUID creation");
    Check(first != second && (first.Data3 & 0xf000) == 0x4000 &&
          (first.Data4[0] & 0xc0) == 0x80, "UUID version and variant");
    TIMECAPS caps{};
    Check(timeGetDevCaps(nullptr, sizeof(caps)) == TIMERR_NOCANDO, "timer null caps rejected");
    Check(timeGetDevCaps(&caps, sizeof(caps) - 1) == TIMERR_NOCANDO, "timer bad size rejected");
    Check(timeGetDevCaps(&caps, sizeof(caps)) == TIMERR_NOERROR && caps.wPeriodMin == 1,
          "native timer compatibility range");
    Check(timeBeginPeriod(0) == TIMERR_NOCANDO && timeEndPeriod(1) == TIMERR_NOERROR,
          "timer period subset");
    EventAndThreadFixtures();
    MutexAndTlsFixtures();
    MemoryFixtures();
    SettingsFixtures();
    CrashFixture();
    FileCreationFixtures();
    if (failures) return 1;
    std::puts("Platform wait/thread/TLS/memory contracts passed");
    return 0;
}
