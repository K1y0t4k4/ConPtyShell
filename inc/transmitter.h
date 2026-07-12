#pragma once
// Standard
#include <map>
#include <span>
#include <string>
#include <vector>
#include <memory>
#include <optional>

// Windows LIB
#include <windows.h>
#include <winhttp.h>

// Internal
#include "raii.h"


using Headers = std::map<std::wstring,std::wstring>;
class Response {
private:
    unsigned long statusCode_;
    std::vector<char> body_;

public:
    Response(unsigned long statusCode, std::vector<char> body):
        statusCode_{ statusCode },
        body_{ std::move(body) }
    {}

    // Response returns the status code
    unsigned long StatusCode() const noexcept {
        return statusCode_;
    }

    std::span<const char> Body() const noexcept {
        return body_;
    }
};


// When the original object calls the destructor,
// it will also close the HINTERNET in the copy function, so it cannot copied.
class Transmitter: public raii::noncopyable {
    struct Address {
        LPCWSTR host = L"";
        INTERNET_PORT port = 0;
    } address_;

    struct Config {
        bool onHttps = false;
    } config_;

    raii::unique_hinternet hSession_, hConnect_;

public:
    Transmitter() = default;
    bool Init(LPCWSTR, INTERNET_PORT) noexcept;

    Transmitter(Transmitter&& other) noexcept:
        address_{ other.address_ },
        config_{ other.config_ },
        hSession_{ std::move(other.hSession_) },
        hConnect_{ std::move(other.hConnect_) }
    {}


    Transmitter& operator=(Transmitter&& other) noexcept {
        if (this != &other) {
            address_ = other.address_;
            config_ = other.config_;
            hSession_ = std::move(other.hSession_);
            hConnect_ = std::move(other.hConnect_);
        }
        return *this;
    }

    void BaseConfig(
        bool
    );

    std::optional<Response> Get(
        const std::wstring&,
        const Headers& = {}
    ) const;

    std::optional<Response> Post(
        const std::wstring&,
        std::shared_ptr<char[]>,
        size_t,
        const Headers& = {}
    ) const;

    bool WebSocketShell(LPCWSTR path, std::string&& commandLine, short col, short row);
};
