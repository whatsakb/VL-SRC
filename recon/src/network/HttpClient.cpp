#include "HttpClient.h"
#include <stdexcept>

HttpClient& HttpClient::get() {
    static HttpClient instance;
    return instance;
}

HttpResponse HttpClient::get(const std::string& url) {
    return request("GET", url, "", "");
}

HttpResponse HttpClient::post(const std::string& url, const std::string& body,
                               const std::string& contentType) {
    return request("POST", url, body, contentType);
}

HttpResponse HttpClient::request(const std::string& method, const std::string& url,
                                  const std::string& body, const std::string& contentType) {
    HttpResponse resp;

    HINTERNET hSession = WinHttpOpen(m_userAgent.c_str(),
                                     WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                     WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return resp;

    // Parse URL
    URL_COMPONENTS uc = {};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {}, path[1024] = {};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 255;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 1023;

    std::wstring wurl(url.begin(), url.end());
    WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc);

    HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
    if (!hConnect) { WinHttpCloseHandle(hSession); return resp; }

    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    std::wstring wmeth(method.begin(), method.end());
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, wmeth.c_str(), path,
                                             nullptr, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return resp;
    }

    std::wstring headers;
    if (!contentType.empty()) {
        headers = L"Content-Type: ";
        headers += std::wstring(contentType.begin(), contentType.end());
    }

    BOOL ok = WinHttpSendRequest(hRequest,
                                  headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                                  headers.empty() ? 0 : (DWORD)-1,
                                  body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)body.data(),
                                  (DWORD)body.size(),
                                  (DWORD)body.size(), 0);
    if (ok) {
        WinHttpReceiveResponse(hRequest, nullptr);
        DWORD status = 0, statusSize = sizeof(status);
        WinHttpQueryHeaders(hRequest,
                            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, nullptr);
        resp.statusCode = (int)status;

        char buf[4096];
        DWORD read = 0;
        while (WinHttpReadData(hRequest, buf, sizeof(buf) - 1, &read) && read > 0) {
            buf[read] = '\0';
            resp.body += buf;
        }
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return resp;
}
