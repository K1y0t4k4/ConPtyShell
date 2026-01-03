#include <string>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <stdexcept>

#include <windows.h>


class ConPtyShellException : public std::runtime_error {
public:
    ConPtyShellException(const std::string& reason):
        std::runtime_error{ reason }
    {}

    ConPtyShellException(const char* reason):
        std::runtime_error{ reason }
    {}
};


void __cdecl threadReadPipe(HANDLE outputPipeRead) {
    HANDLE hPipe{ outputPipeRead };
    char buffer[1024]{};
    const DWORD bufferSize{ 1024 };
    DWORD readSize{};
    DWORD writtenSize{};
    bool readSuccess{ false };
    HANDLE hConsole{ ::GetStdHandle(STD_OUTPUT_HANDLE) };
    do {
        std::memset(buffer, 0, bufferSize);
        readSuccess = ::ReadFile(hPipe, buffer, bufferSize, &readSize, NULL);
        ::WriteFile(hConsole, buffer, readSize, &writtenSize, NULL);
    } while (readSuccess && readSize >= 0);
}

void __cdecl threadWritePipe(HANDLE inputPipeWrite, HANDLE hChildProcess) {
    HANDLE hPipe{ inputPipeWrite };
    
    DWORD bufferSize{ 1024 };
    DWORD readSize{};
    DWORD writtenSize{};
    bool writeSuccess{ false };
    HANDLE hConsole{ ::GetStdHandle(STD_INPUT_HANDLE) };
    do {
        // ! The buffer must be declared and initialized within the scope of the do-while loop,
        // ! otherwise there will be a magical bug.
        char buffer[1024]{};
        ::ReadFile(hConsole, buffer, bufferSize, &readSize, NULL);
        writeSuccess = ::WriteFile(hPipe, buffer, static_cast<DWORD>(std::strlen(buffer)), &writtenSize, NULL);
    } while (writeSuccess);
    ::TerminateProcess(hChildProcess, 0);
}


class ConPtyShell {
private:
    void createPipes(PHANDLE inputPipeRead, PHANDLE inputPipeWrite, PHANDLE outputPipeRead, PHANDLE outputPipeWrite) {
        SECURITY_ATTRIBUTES sec{};
        ZeroMemory(&sec, sizeof(SECURITY_ATTRIBUTES));
        sec.nLength = sizeof(SECURITY_ATTRIBUTES);
        sec.bInheritHandle = 1;
        sec.lpSecurityDescriptor = NULL;

        if (!::CreatePipe(inputPipeRead, inputPipeWrite, &sec, 0x1000))
            throw ConPtyShellException("Could not create the InputPipe");
        if (!::CreatePipe(outputPipeRead, outputPipeWrite, &sec, 0x1000))
            throw ConPtyShellException("Could not create the InputPipe");
    }

    void initConsole(PHANDLE oldStdIn, PHANDLE oldStdOut, PHANDLE oldStdErr) {
        *oldStdIn = ::GetStdHandle(STD_INPUT_HANDLE);
        *oldStdOut = ::GetStdHandle(STD_OUTPUT_HANDLE);
        *oldStdErr = ::GetStdHandle(STD_ERROR_HANDLE);

        HANDLE hStdout = ::CreateFileA(
            "CONOUT$",
            GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            NULL,
            OPEN_EXISTING, NULL, NULL
        );

        HANDLE hStdin = ::CreateFileA(
            "CONIN$",
            GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            NULL,
            OPEN_EXISTING, NULL, NULL
        );

        ::SetStdHandle(STD_INPUT_HANDLE, hStdin);
        ::SetStdHandle(STD_ERROR_HANDLE, hStdout);
        ::SetStdHandle(STD_OUTPUT_HANDLE, hStdout);
    }

    void initWSA() {
        WSAData data{};
        if (!::WSAStartup(MAKEWORD(2, 2), &data))
            throw ConPtyShellException("WSAStartup failed");
    }

    void enableVirtualTerminalSequenceProcessing() {
        DWORD outConsoleMode = 0;
        HANDLE hStdOut = ::GetStdHandle(STD_OUTPUT_HANDLE);
        if (!::GetConsoleMode(hStdOut, &outConsoleMode))
            throw ConPtyShellException("Could not get console mode");

        outConsoleMode |= ENABLE_VIRTUAL_TERMINAL_PROCESSING | DISABLE_NEWLINE_AUTO_RETURN;
        if (!::SetConsoleMode(hStdOut, outConsoleMode))
            throw ConPtyShellException("Could not enable virtual terminal processing");
    }

    HRESULT createPseudoConsoleWritePipe(HPCON* handlePseudoConsole, HANDLE inputPipeRead, HANDLE outputPipeWrite, COORD consoleSize) {
        ConPtyShell::enableVirtualTerminalSequenceProcessing();
        return ::CreatePseudoConsole(
            consoleSize,
            inputPipeRead,
            outputPipeWrite,
            0, handlePseudoConsole
        );
    }

    STARTUPINFOEX configureProcessThread(HPCON handlePseudoConsole, DWORD_PTR attribute) {
        size_t size{ 0 };
        
        if (::InitializeProcThreadAttributeList(NULL, 1, 0, &size))
            throw ConPtyShellException("Could not calculate the number of bytes for the attribute list");

        STARTUPINFOEX startupInfo{};
        ZeroMemory(&startupInfo, sizeof(STARTUPINFOEX));
        startupInfo.StartupInfo.cb = sizeof(STARTUPINFOEX);
        startupInfo.lpAttributeList = static_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(std::calloc(0, size));
        if (!::InitializeProcThreadAttributeList(startupInfo.lpAttributeList, 1, 0, &size))
            throw ConPtyShellException("Could not set up attribute list");

        if (!::UpdateProcThreadAttribute(
            startupInfo.lpAttributeList,
            0, attribute,
            handlePseudoConsole,
            sizeof(handlePseudoConsole),
            NULL, NULL
        ))
            throw ConPtyShellException("Could not set pseudoconsole thread attribute.");
        
        return startupInfo;
    }

    PROCESS_INFORMATION runProcess(STARTUPINFOEX* startupInfo, const std::string& commandLine) {
        PROCESS_INFORMATION pInfo{};
        SECURITY_ATTRIBUTES pSec{};
        SECURITY_ATTRIBUTES tSec{};
        ZeroMemory(&pInfo, sizeof(PROCESS_INFORMATION));
        ZeroMemory(&pSec, sizeof(SECURITY_ATTRIBUTES));
        ZeroMemory(&tSec, sizeof(SECURITY_ATTRIBUTES));

        pSec.nLength = sizeof(SECURITY_ATTRIBUTES);
        tSec.nLength = sizeof(SECURITY_ATTRIBUTES);

        if (!::CreateProcessA(
            NULL,
            (LPSTR)commandLine.c_str(),
            &pSec, &tSec, false,
            EXTENDED_STARTUPINFO_PRESENT,
            NULL, NULL,
            &startupInfo->StartupInfo, &pInfo
        ))
            throw ConPtyShellException("Could not create process.");

        return pInfo;
    }

    PROCESS_INFORMATION createChildProcessWithPseudoConsole(HPCON handlePseudoConsole, const std::string& commandLine) {
        STARTUPINFOEX startupInfo{ ConPtyShell::configureProcessThread(handlePseudoConsole, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE) };
        return ConPtyShell::runProcess(&startupInfo, commandLine);
    }

public:
    ConPtyShell() = default;
    std::string SpawnConPtyShell(COORD consoleSize, const std::string& commandLine) {
        HANDLE inputPipeRead{ NULL }, inputPipeWrite{ NULL }, outputPipeRead{ NULL }, outputPipeWrite{ NULL };
        createPipes(&inputPipeRead, &inputPipeWrite, &outputPipeRead, &outputPipeWrite);
        
        HANDLE oldStdIn{ NULL }, oldStdOut{ NULL }, oldStdErr{ NULL };
        initConsole(&oldStdIn, &oldStdOut, &oldStdErr);

        bool newConsoleAllocated = false;
        if (!::GetConsoleWindow()) {
            ::AllocConsole();
            ::ShowWindow(::GetConsoleWindow(), SW_HIDE);
            newConsoleAllocated = true;
        }

        HPCON hPC{ NULL };
        HRESULT hResult = createPseudoConsoleWritePipe(&hPC, inputPipeRead, outputPipeWrite, consoleSize);
        if (FAILED(hResult))
            return "[Error] Could not create psuedo console.";

        PROCESS_INFORMATION childProcessInfo{ createChildProcessWithPseudoConsole(hPC, commandLine) };

        // thread start
        std::thread threadRead{ threadReadPipe, outputPipeRead };
        std::thread threadWrite{ threadWritePipe, inputPipeWrite, childProcessInfo.hProcess };

        // Note: We can close the handles to the PTY-end of the pipes here
        // because the handles are dup'ed into the ConHost and will be released
        // when the ConPTY is destroyed.
        if (inputPipeRead) CloseHandle(inputPipeRead);
        if (outputPipeWrite) CloseHandle(outputPipeWrite);
        ::WaitForSingleObject(childProcessInfo.hProcess, INFINITE);

        // thread detch
        threadWrite.join();
        threadRead.detach();

        ::SetStdHandle(STD_INPUT_HANDLE, oldStdIn);
        ::SetStdHandle(STD_OUTPUT_HANDLE, oldStdOut);
        ::SetStdHandle(STD_ERROR_HANDLE, oldStdErr);
        if (newConsoleAllocated) ::FreeConsole();
        ::CloseHandle(childProcessInfo.hThread);
        ::CloseHandle(childProcessInfo.hProcess);
        
        if (hPC) ::ClosePseudoConsole(hPC);
        if (inputPipeWrite) CloseHandle(inputPipeWrite);
        if (outputPipeRead) CloseHandle(outputPipeRead);
        return "ConPtyShell kindly exited.\r\n";
    }
};

int main(void) {
    std::string output{};
    ConPtyShell conpty{};
    COORD consoleSize{};
    CONSOLE_SCREEN_BUFFER_INFO csbi{};
    HANDLE hConsole{ ::GetStdHandle(STD_OUTPUT_HANDLE) };
    if (::GetConsoleScreenBufferInfo(hConsole, &csbi)) {
        consoleSize.X = csbi.srWindow.Right - csbi.srWindow.Left + 1;
        consoleSize.Y = csbi.srWindow.Bottom - csbi.srWindow.Top + 1;
    }
    try {
        output = conpty.SpawnConPtyShell(consoleSize, "cmd.exe");
    } catch (const std::exception& e) {
        std::cout << e.what() << '\n';
    }
    std::cout << output;
}
