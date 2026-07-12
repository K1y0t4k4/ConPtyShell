#include "transmitter.h"

// Standard
#include <format>
#include <thread>
#include <cstring>
#include <cstdlib>
#include <optional>

// Windows LIB
#include <windows.h>
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")

// Internal
#include "conpty.h"
#include "raii.h"


// Internal Class
inline namespace {
    class Requester final : public raii::noncopyable {
    private:
        raii::unique_hinternet hRequest_;

    public:
        Requester() = default;
        bool Init(
            HINTERNET,
            LPCWSTR,
            LPCWSTR,
            bool
        ) noexcept;

        Requester(Requester&& other) noexcept:
            hRequest_(std::move(other.hRequest_))
        {}

        Requester& operator =(Requester&& other) noexcept {
            if (this != &other)
                hRequest_ = std::move(other.hRequest_);
            return *this;
        }

        bool AddHeaders(const Headers&) const;
        bool Send() const;
        bool Send(std::shared_ptr<char[]>, size_t) const;
        std::optional<Response> Recv() const;
    };


    class RemoteConsole final: public raii::noncopyable {
    private:
        bool isClosed_{ false };
        bool onHttps_{false};
        raii::unique_hinternet hRequest_;
        raii::unique_hinternet hWebsocket_;

    public:
        RemoteConsole() = default;
        bool Init(HINTERNET, LPCWSTR, bool) noexcept;
        ~RemoteConsole();

        RemoteConsole(RemoteConsole&& other) noexcept:
            isClosed_{ other.isClosed_ },
            onHttps_{ other.onHttps_ },
            hRequest_(std::move(other.hRequest_)),
            hWebsocket_(std::move(other.hWebsocket_))
        {}

        RemoteConsole& operator =(RemoteConsole&& other) noexcept {
            if (this != &other) {
                isClosed_ = other.isClosed_;
                onHttps_ = other.onHttps_;
                hRequest_ = std::move(other.hRequest_);
                hWebsocket_ = std::move(other.hWebsocket_);
            }

            return *this;
        }

        bool Launch(std::string&& commandLine, short col, short row) noexcept;
        bool Close(unsigned char*, unsigned int) noexcept;
    };
}


bool Requester::Init(
    HINTERNET hConnect,
    LPCWSTR path,
    LPCWSTR method,
    bool onHttps
) noexcept {
    DWORD httpFlags = WINHTTP_FLAG_REFRESH;
    if (onHttps) httpFlags |= WINHTTP_FLAG_SECURE; // turn on Https

    hRequest_ = raii::unique_hinternet(::WinHttpOpenRequest(
        hConnect,
        method,
        path,
        NULL,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        httpFlags
    ));
    if (!hRequest_) return false;

    if (onHttps) {
        DWORD flags = SECURITY_FLAG_IGNORE_UNKNOWN_CA |
            SECURITY_FLAG_IGNORE_CERT_DATE_INVALID    |
            SECURITY_FLAG_IGNORE_CERT_CN_INVALID      |
            SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
        if (!::WinHttpSetOption(hRequest_.get(), WINHTTP_OPTION_SECURITY_FLAGS, &flags, sizeof(flags)))
            return false;
    } // ignore invalid certificates

    if (!std::wcsncmp(method, L"GET", std::wcslen(method))) { // Unlimited blocking receive server-side data
        if (!::WinHttpSetTimeouts(hRequest_.get(), 5000, 5000, 5000, INFINITY))
            return false;
    }

    return true;
}


// AddHeaders adds the headers to the Requester
bool Requester::AddHeaders(const Headers& headers) const {
    std::wstring header{};
    for (auto& [key, value] : headers) {
        header = std::format(L"{}: {}\r\n", key, value);
        if (!::WinHttpAddRequestHeaders(
            hRequest_.get(),
            header.c_str(),
            header.length(),
            WINHTTP_ADDREQ_FLAG_ADD
        )) return false;
    }
    return true;
}


// Send sends empty data to the server-side
bool Requester::Send() const {
    if (!::WinHttpSendRequest(
        hRequest_.get(),
        WINHTTP_NO_ADDITIONAL_HEADERS, 0,
        WINHTTP_NO_REQUEST_DATA, 0, 0, 0
    )) return false;
    return true;
}


// Send sends data to the server-side
bool Requester::Send(std::shared_ptr<char[]> data, size_t dataLength) const {
    if (!::WinHttpSendRequest(
        hRequest_.get(),
        WINHTTP_NO_ADDITIONAL_HEADERS, 0,
        data.get(), dataLength, dataLength, 0
    )) return false;
    return true;
}


// Recv accepts data to the server-side
std::optional<Response> Requester::Recv() const {
    if (!::WinHttpReceiveResponse(hRequest_.get(), NULL))
        return std::nullopt;

    // get the status code
    DWORD statusCode = 0;
    DWORD statusSize = sizeof(DWORD);
    if (!::WinHttpQueryHeaders(
        hRequest_.get(),
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,
        &statusCode,
        &statusSize, NULL
    )) return std::nullopt;

    
    std::vector<char> body;
    body.reserve(1024);

    char buffer[1024];
    const unsigned long bufferSize{ 1024 };
    DWORD readSize{};

    do {
        if (!::WinHttpReadData(hRequest_.get(), buffer, bufferSize, &readSize)) {
            return std::nullopt;
        }
        if (readSize == 0) break; // read completely

        body.insert(body.end(), buffer, buffer + readSize);
    } while (readSize > 0);
    return Response{statusCode, std::move(body)};
}


bool RemoteConsole::Init(HINTERNET hConnect, LPCWSTR path, bool onHttps) noexcept {
    hRequest_ = raii::unique_hinternet(::WinHttpOpenRequest(
        hConnect,
        L"GET",
        path,
        NULL,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        0
    ));
    if (!hRequest_) return false;

    if (onHttps) {
        DWORD flags = SECURITY_FLAG_IGNORE_UNKNOWN_CA |
            SECURITY_FLAG_IGNORE_CERT_DATE_INVALID    |
            SECURITY_FLAG_IGNORE_CERT_CN_INVALID      |
            SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
        if (!::WinHttpSetOption(hRequest_.get(), WINHTTP_OPTION_SECURITY_FLAGS, &flags, sizeof(flags)))
            return false;
    } // ignore invalid certificates

    if (!::WinHttpSetOption(
        hRequest_.get(),
        WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET,
        NULL,
        0
    )) return false;

    if (!::WinHttpSendRequest(
        hRequest_.get(),
        WINHTTP_NO_ADDITIONAL_HEADERS,
        0,
        NULL,
        0,
        0,
        NULL
    )) return false;

    if (!::WinHttpReceiveResponse(hRequest_.get(), NULL))
        return false;

    DWORD status{};
    DWORD statusSize{ sizeof(status) };
    if (!::WinHttpQueryHeaders(
        hRequest_.get(),
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,
        &status,
        &statusSize,
        WINHTTP_NO_HEADER_INDEX
    )) return false;

    if (status != HTTP_STATUS_SWITCH_PROTOCOLS) // upgrade to websocket
        return false;


    hWebsocket_ = raii::unique_hinternet(::WinHttpWebSocketCompleteUpgrade(hRequest_.get(), NULL));
    if (!hWebsocket_) return false;

    return true;
}


RemoteConsole::~RemoteConsole() {
    if (!isClosed_)
        Close(nullptr, 0);
}


bool RemoteConsole::Close(unsigned char* const reasonBuffer, const unsigned int reasonLength) noexcept {
    if (isClosed_) {
        return true;
    }

    DWORD error = ::WinHttpWebSocketClose(
        hWebsocket_.get(),
        WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS,
        NULL,
        0
    );
    if (error != ERROR_SUCCESS)
        return false;

    if (reasonBuffer != nullptr) {
        USHORT status{};
        DWORD length{};
        error = ::WinHttpWebSocketQueryCloseStatus(
            hWebsocket_.get(),
            &status,
            reasonBuffer,
            reasonLength,
            &length
        );
        if (error != ERROR_SUCCESS)
            return false;
    }

    isClosed_ = true;
    return true;
}


// Send sends results to the server-side
bool RemoteConsole::Launch(std::string&& commandLine, short col, short row) noexcept {
    ConPty pty;
    if (!pty.Start(std::move(commandLine), col, row))
        return false;

    std::thread sendThread{ [](HINTERNET hInternet, HANDLE reader) {
        raii::unique_handle overlappedEvent{ ::CreateEventEx(
            nullptr, nullptr, CREATE_EVENT_MANUAL_RESET, EVENT_ALL_ACCESS
        ) };
        OVERLAPPED overlapped{ .hEvent=overlappedEvent.get() };
        bool overlapping = false;

        constexpr DWORD bufferSize = 2048 ;
        unsigned char buffer[bufferSize]{};
        DWORD readSize{};

        for (;;) {
            std::memset(buffer, 0, bufferSize);
            if (!::ReadFile(
                reader, buffer,
                bufferSize, &readSize, NULL
            )) {
                if (ERROR_IO_PENDING != ::GetLastError()) break;
                overlapping = true;
            }

            if (NO_ERROR != ::WinHttpWebSocketSend(
                hInternet, WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE,
                buffer, readSize
            )) break;

            if (overlapping) {
                overlapping = false;
                if (WAIT_OBJECT_0 != ::WaitForSingleObjectEx(overlapped.hEvent, INFINITE, true))
                    break;

                readSize = static_cast<DWORD>(overlapped.InternalHigh);
            }

            if (readSize == 0) break;
        };
    }, hWebsocket_.get(), pty.OutsideRead.get() };

    constexpr DWORD size = 1024;
    char buffer[size]{};
    DWORD read = 0, written = 0;
    WINHTTP_WEB_SOCKET_BUFFER_TYPE type;

    for (;;) {
        if (!pty.IsActive()) break;
        std::memset(buffer, 0, size);
        if (NO_ERROR != ::WinHttpWebSocketReceive(hWebsocket_.get(), buffer, size, &read, &type)) break;

        if (read == 0) break;
        ::WriteFile(pty.OutsideWrite.get(), buffer, read, &written, nullptr);
    }

    if (pty.OutsideRead) ::CancelIoEx(pty.OutsideRead.get(), nullptr);
    sendThread.join();
    return true;
}


bool Transmitter::Init(LPCWSTR host, INTERNET_PORT port) noexcept {
    address_.host = host;
    address_.port = port;

    config_.onHttps = false;

    hSession_ = raii::unique_hinternet(::WinHttpOpen(
        L"Mozilla/5.0",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0
    )); 
    if (!hSession_) return false;;

    hConnect_ = raii::unique_hinternet(::WinHttpConnect(
        hSession_.get(),
        address_.host,
        address_.port,
        0
    ));
    if (!hConnect_) return false;

    return true;
}


// Basic settings for transmitter
void Transmitter::BaseConfig(bool onHttps) {
    config_.onHttps = onHttps;
}


// Get sends a GET request to the server-side based on the provided URI
std::optional<Response> Transmitter::Get(
    const std::wstring& path,
    const std::map<std::wstring,std::wstring>& headers
) const {
    Requester requester;
    if (!requester.Init(hConnect_.get(), path.c_str(), L"GET", config_.onHttps))
        return std::nullopt;

    if (!headers.empty()) requester.AddHeaders(headers);

    if (!requester.Send())
        return std::nullopt;

    return requester.Recv();
}


// Post sends a POST request to the server-side based on the provided URI
std::optional<Response> Transmitter::Post(
    const std::wstring& path,
    std::shared_ptr<char[]> data,
    size_t dataLength,
    const Headers& headers
) const {
    Requester requester;
    if (!requester.Init(hConnect_.get(), path.c_str(), L"POST", config_.onHttps))
        return std::nullopt;
    if (!headers.empty()) requester.AddHeaders(headers);
    
    // * This buffer(data) must remain available
    // * until the request handle is closed or the call to WinHttpReceiveResponse has completed.
    // * https://learn.microsoft.com/en-us/windows/win32/api/winhttp/nf-winhttp-winhttpsendrequest
    if (data) {
        if (!requester.Send(data, dataLength)) return std::nullopt;
    } else {
        if (!requester.Send()) return std::nullopt;
    }
    return requester.Recv();
}


// WebSocketShell creates a interactive shell that uses WebSocket communication
bool Transmitter::WebSocketShell(LPCWSTR path, std::string&& commandLine, short col, short row) {
    RemoteConsole console;
    if (!console.Init(hConnect_.get(), path, config_.onHttps))
        return false;

    return console.Launch(std::move(commandLine), col, row);
}
