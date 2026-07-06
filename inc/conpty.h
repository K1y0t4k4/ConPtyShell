#pragma once

#include <windows.h>

#include <string>

#include "raii.h"


class ConPty: raii::noncopyable {
public:
    raii::unique_handle OutsideRead, OutsideWrite;

private:
    std::string commandLine_{ "powershell.exe" };
    short col_ = 120, row_ = 30;

    raii::unique_hpc hPc_;
    raii::unique_process_information pi_;

public:
    bool Start(std::string&& commandLine, short col, short row) noexcept;
    bool IsActive() const noexcept;
    bool Resize(short col, short row) noexcept;

private:
    HRESULT createPcon() noexcept;
    HRESULT launchShell() noexcept;
};
