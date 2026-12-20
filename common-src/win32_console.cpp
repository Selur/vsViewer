#pragma comment (lib, "kernel32.lib")
#pragma comment (lib, "user32.lib")
#if defined(_WIN32)

#include "win32_console.h"

#include <atomic>
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <thread>

namespace {

// One standard stream that was a pipe or file when vsViewer started (e.g. Hybrid reading the preview's output):
// its writes go through an own pipe, a thread copies each chunk to the console and to the original target.
struct StreamTee
{
    DWORD stdHandleId;
    FILE *stream;
    HANDLE original = INVALID_HANDLE_VALUE;
    HANDLE pipeWrite = INVALID_HANDLE_VALUE;
    int pipeFd = -1;
    std::atomic<HANDLE> console{INVALID_HANDLE_VALUE};

    StreamTee(DWORD id, FILE *file) : stdHandleId(id), stream(file) {}

    static bool redirected(HANDLE handle)
    {
        if (handle == nullptr || handle == INVALID_HANDLE_VALUE)
            return false;
        const DWORD type = GetFileType(handle);
        return type == FILE_TYPE_PIPE || type == FILE_TYPE_DISK;
    }

    // before AllocConsole(): remember the original target, if there is one worth keeping
    void capture()
    {
        const HANDLE handle = GetStdHandle(stdHandleId);
        if (!redirected(handle))
            return;
        // the CRT may close the handle when the stream is reopened; keep an own copy
        DuplicateHandle(GetCurrentProcess(), handle, GetCurrentProcess(), &original, 0, FALSE, DUPLICATE_SAME_ACCESS);
    }

    // after the stream was pointed at the console: put the pipe in its place, child processes inherit it too
    void attach()
    {
        if (original == INVALID_HANDLE_VALUE)
            return;
        const HANDLE previous = console.exchange(CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                                             OPEN_EXISTING, 0, nullptr));
        if (previous != INVALID_HANDLE_VALUE)
            CloseHandle(previous);
        if (pipeFd == -1) {
            HANDLE pipeRead = INVALID_HANDLE_VALUE;
            if (!CreatePipe(&pipeRead, &pipeWrite, nullptr, 0))
                return;
            pipeFd = _open_osfhandle(reinterpret_cast<intptr_t>(pipeWrite), _O_WRONLY | _O_BINARY);
            if (pipeFd == -1)
                return;
            std::thread([this, pipeRead]() { this->copy(pipeRead); }).detach();
        }
        fflush(stream);
        _dup2(pipeFd, _fileno(stream));  // also sets the process' standard handle
        _dup2(pipeFd, stdHandleId == STD_OUTPUT_HANDLE ? 1 : 2);  // embedded Python takes fd 1/2 even if the stream moved
        SetStdHandle(stdHandleId, pipeWrite);
        setvbuf(stream, nullptr, _IONBF, 0);
    }

    void copy(HANDLE pipeRead)
    {
        char buffer[4096];
        DWORD read = 0;
        while (ReadFile(pipeRead, buffer, sizeof(buffer), &read, nullptr) && read > 0) {
            DWORD written = 0;
            WriteFile(original, buffer, read, &written, nullptr);
            const HANDLE target = console.load();
            if (target != INVALID_HANDLE_VALUE)
                WriteFile(target, buffer, read, &written, nullptr);
        }
    }
};

StreamTee outTee(STD_OUTPUT_HANDLE, stdout);
StreamTee errTee(STD_ERROR_HANDLE, stderr);

}  // namespace

void AttachedConsole::init()
{
    if (console)
        return;

    static const bool captured = [] {
        outTee.capture();
        errTee.capture();
        return true;
    }();
    (void)captured;

    if (!AllocConsole())
        return;

    console = GetConsoleWindow();
    if (!console)
        return;

    freopen_s(&file, "CONOUT$", "w", stderr);
    freopen_s(&file, "CONOUT$", "w", stdout);
    outTee.attach();
    errTee.attach();

    HANDLE handle = GetStdHandle(STD_ERROR_HANDLE);
    DWORD mode;
    GetConsoleMode(handle, &mode);
    mode |= ENABLE_VIRTUAL_TERMINAL_PROCESSING;
    mode |= DISABLE_NEWLINE_AUTO_RETURN;
    SetConsoleMode(handle, mode);
}

AttachedConsole::AttachedConsole() : console(NULL), file(nullptr)
{
    init();
    if (console)
        ShowWindow(console, SW_HIDE);
}

bool AttachedConsole::visible()
{
    if (!console)
        return false;

    return IsWindowVisible(console);
}

void AttachedConsole::show()
{
    if (!console)
    {
        init();
        if (!console)
            return;
    }

    ShowWindow(console, SW_SHOWNOACTIVATE);
}

void AttachedConsole::hide()
{
    if (!console)
        return;

    clear();
    ShowWindow(console, SW_HIDE);
}

void AttachedConsole::destroy()
{
    if (!console)
        return;

    clear();

    FreeConsole();
}

void AttachedConsole::clear()
{
    std::wcerr.clear();
    std::wcout.clear();
    std::wclog.clear();
    std::cerr.clear();
    std::cout.clear();
    std::clog.clear();

    if (console)
    {
        SetConsoleTextAttribute(console, 0);
    }
}

#endif
