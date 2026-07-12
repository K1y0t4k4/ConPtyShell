#include <windows.h>

#include <memory>

#include "conpty.h"
#include "raii.h"


bool ConPty::Start(std::string&& commandLine, short col, short row) noexcept {
    commandLine_ = commandLine;
    col_ = col;
    row_ = row;

    if (S_OK != createPcon() || S_OK != launchShell()) return false;

    const HANDLE hStdin{ ::GetStdHandle(STD_INPUT_HANDLE) };
    DWORD consoleMode = 0;
    ::GetConsoleMode(hStdin, &consoleMode);
    consoleMode &= ~ENABLE_ECHO_INPUT;
    consoleMode &= ~ENABLE_LINE_INPUT;
    consoleMode |= ENABLE_VIRTUAL_TERMINAL_INPUT;

    ::SetConsoleMode(hStdin, consoleMode);


    return true;
}


bool ConPty::IsActive() const noexcept {
    DWORD exitCode = 0;
    ::GetExitCodeProcess(pi_.get().hProcess, &exitCode);
    return exitCode == STILL_ACTIVE;
}


bool ConPty::Resize(short col, short row) noexcept {
    col_ = col;
    row_ = row;
    return ::ResizePseudoConsole(hPc_.get(), {col_, row_}) == S_OK;
}


HRESULT ConPty::createPcon() noexcept {
    HRESULT hr{ E_UNEXPECTED };
    raii::unique_handle terminalRead, terminalWrite;

    if (
        ::CreatePipe(terminalRead.put_abi(), OutsideWrite.put_abi(), NULL, 0) &&
        ::CreatePipe(OutsideRead.put_abi(), terminalWrite.put_abi(), NULL, 0)
    ) hr = ::CreatePseudoConsole({col_, row_}, terminalRead.get(), terminalWrite.get(), 0, hPc_.put_abi());

    return hr;
}


HRESULT ConPty::launchShell() noexcept {
    HRESULT hr{ E_UNEXPECTED };

    SIZE_T size = 0;
    ::InitializeProcThreadAttributeList(nullptr, 1, 0, &size);

    STARTUPINFOEXA si{};
    si.StartupInfo.cb = sizeof(STARTUPINFOEXA);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    auto attrList{ std::make_unique<std::byte[]>(size) };
    si.lpAttributeList = reinterpret_cast<PPROC_THREAD_ATTRIBUTE_LIST>(attrList.get());

    if (!::InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &size))
        return HRESULT_FROM_WIN32(::GetLastError());

    if (!::UpdateProcThreadAttribute(
        si.lpAttributeList, 0,
        PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
        hPc_.get(), sizeof(HPCON),
        nullptr, nullptr
    )) return HRESULT_FROM_WIN32(::GetLastError());

    hr = ::CreateProcessA(
        nullptr, commandLine_.data(),
        nullptr, nullptr, false,
        EXTENDED_STARTUPINFO_PRESENT,
        nullptr, nullptr,
        &si.StartupInfo, pi_.put_abi()
    ) ? S_OK : HRESULT_FROM_WIN32(::GetLastError());

    ::DeleteProcThreadAttributeList(si.lpAttributeList);
    return hr;
}
