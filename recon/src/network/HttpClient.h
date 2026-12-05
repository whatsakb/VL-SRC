#pragma once
#include <string>
#include <windows.h>
#include <winhttp.h>

struct HttpResponse {
    int statusCode = 0;
    std::string body;
    bool ok() const { return statusCode >= 200 && statusCode < 300; }
};

class HttpClient {
public:
    static HttpClient& get();

    HttpResponse get(const std::string& url);
    HttpResponse post(const std::string& url, const std::string& body,
                      const std::string& contentType = "application/json");

    void setUserAgent(const std::wstring& ua) { m_userAgent = ua; }

private:
    HttpClient() = default;

    HttpResponse request(const std::string& method, const std::string& url,
                         const std::string& body, const std::string& contentType);

    std::wstring m_userAgent = L"VapeLite/1.0";
};
