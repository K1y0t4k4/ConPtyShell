#pragma once

#include <windows.h>
#include <winhttp.h>


// use to automatically manage handle by RAII
namespace raii {
    class noncopyable {
    protected:
        noncopyable() = default;
        ~noncopyable() = default;

    public:
        noncopyable(const noncopyable&) = delete;
        noncopyable& operator =(const noncopyable&) = delete;
    };


    template<typename HandleType, typename ClosePolicy, ClosePolicy CloseFunc>
    class unique_any: public noncopyable {
    private:
        HandleType element_;

    public:
        unique_any() noexcept: element_(HandleType()) {}
        explicit unique_any(HandleType handle) noexcept: element_(handle) {}
        ~unique_any() noexcept {
            if (element_ != HandleType())
                CloseFunc(element_);
        }

        unique_any(unique_any&& other) noexcept {
            element_ = other.element_;
            other.element_ = HandleType();
        }
        unique_any& operator =(unique_any&& other) noexcept {
            if (this != &other) {
                reset(other.element_);
                other.element_ = HandleType();
            }
            return *this;
        }

        void reset(HandleType handle = HandleType()) noexcept {
            if (is_valid())
                CloseFunc(element_);

            element_ = handle;
        }

        [[nodiscard]] HandleType release() noexcept {
            HandleType temp = element_;
            element_ = HandleType();
            return temp;
        }

        HandleType get() const noexcept {
            return element_;
        }

        HandleType* put() noexcept {
            reset();
            return &element_;
        }

        HandleType* put_abi() noexcept {
            return &element_;
        }

        explicit operator bool() const noexcept {
            return is_valid();
        }

    private:
        bool is_valid() const noexcept {
            return element_ != HandleType() && element_ != INVALID_HANDLE_VALUE;
        }
    };


    using unique_handle = unique_any<HANDLE, decltype(&::CloseHandle), ::CloseHandle>;
    using unique_hpc = unique_any<HPCON, decltype(&::ClosePseudoConsole), ::ClosePseudoConsole>;
    using unique_hinternet = unique_any<HINTERNET, decltype(&::WinHttpCloseHandle), ::WinHttpCloseHandle>;


    class unique_process_information: public noncopyable {
    private:
        PROCESS_INFORMATION element_;

    public:
        unique_process_information() noexcept {
            ZeroMemory(&element_, sizeof(element_));
        }
        explicit unique_process_information(PROCESS_INFORMATION& pi) noexcept {
            element_ = pi;
            ZeroMemory(&pi, sizeof(pi));
        }
        ~unique_process_information() noexcept {
            reset();
        }

        unique_process_information(unique_process_information&& other) noexcept {
            element_ = other.element_;
            ZeroMemory(&other.element_, sizeof(other.element_));
        }
        unique_process_information& operator =(unique_process_information&& other) noexcept {
            if (this != &other) {
                reset();
                element_ = other.element_;
                ZeroMemory(&other.element_, sizeof(other.element_));
            }
            return *this;
        }

        void reset() noexcept {
            if (element_.hThread)
                ::CloseHandle(element_.hThread);

            if (element_.hProcess)
                ::CloseHandle(element_.hProcess);

            ZeroMemory(&element_, sizeof(element_));
        }

        const PROCESS_INFORMATION& get() const noexcept { return element_; }

        [[nodiscard]] PROCESS_INFORMATION release() noexcept {
            PROCESS_INFORMATION temp = element_;
            ZeroMemory(&element_, sizeof(element_));
            return temp;
        }

        PROCESS_INFORMATION* put() noexcept {
            reset();
            return &element_;
        }

        PROCESS_INFORMATION* put_abi() noexcept {
            return &element_;
        }
    };
}