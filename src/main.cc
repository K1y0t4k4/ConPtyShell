#include <windows.h>

#include <thread>
#include <iostream>

#include "raii.h"
#include "conpty.h"

int main(void) {
    short col = 120, row = 30;
    CONSOLE_SCREEN_BUFFER_INFO csbi{};
    const HANDLE hConsole{ GetStdHandle(STD_OUTPUT_HANDLE) };
    if (GetConsoleScreenBufferInfo(hConsole, &csbi))
    {
        col = csbi.srWindow.Right - csbi.srWindow.Left + 1;
        row = csbi.srWindow.Bottom - csbi.srWindow.Top + 1;
    }

    bool closed = false;
    ConPty pty{};
    if (!pty.Start("powershell.exe", col, row)) return -1;
    
    std::thread outputThread{ [&closed](HANDLE OutsideRead) {
        raii::unique_handle overlappedEvent{ ::CreateEventExW(
            nullptr, nullptr, CREATE_EVENT_MANUAL_RESET, EVENT_ALL_ACCESS
        ) };
        OVERLAPPED overlapped{ .hEvent = overlappedEvent.get() };
        bool overlappedPending = false;

        const HANDLE hStdout{ ::GetStdHandle(STD_OUTPUT_HANDLE) };
        DWORD read = 0, written = 0;
        char buffer[2048];

        while (true) {
            if (!::ReadFile(OutsideRead, buffer, sizeof(buffer), &read, &overlapped)) {
                if (::GetLastError() != ERROR_IO_PENDING) break;
                overlappedPending = true;
            }

            ::WriteFile(hStdout, buffer, read, &written, nullptr);

            if (overlappedPending) {
                overlappedPending = false;
                if (::WaitForSingleObjectEx(overlapped.hEvent, INFINITE, true) != WAIT_OBJECT_0)
                    break;

                read = (DWORD)overlapped.InternalHigh;
            }

            if (read == 0) break;
            if (closed) break;
        }
    }, pty.OutsideRead.get() };

    const HANDLE hStdin{ ::GetStdHandle(STD_INPUT_HANDLE) };
    DWORD read = 0, written = 0;
    char buffer[2048]{};

    while (true) {
        if (!pty.IsActive()) break;
        if (!::ReadFile(hStdin, buffer, sizeof(buffer), &read, nullptr)) break;
        if (!::WriteFile(pty.OutsideWrite.get(), buffer, read, &written, nullptr)) break;
    }

    closed = true;
    if (pty.OutsideRead) ::CancelIoEx(pty.OutsideRead.get(), nullptr);
    outputThread.join();
    std::cout << "Bye~ :)\n";
}
