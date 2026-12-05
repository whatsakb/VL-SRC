#include "UpdateChecker.h"
#include "HttpClient.h"
#include <windows.h>
#include <winhttp.h>
#include <fstream>
#include <thread>
#include <cstring>

// Update endpoint confirmed from binary string at 0x1404415f8
static const char* kUpdateUrl = "http://www.vape.gg/update.php?us=1";

UpdateChecker& UpdateChecker::get() {
    static UpdateChecker instance;
    return instance;
}

bool UpdateChecker::check() {
    HttpResponse resp = HttpClient::get().get(kUpdateUrl);
    if (!resp.ok() || resp.body.empty()) {
        m_status = Status::UpToDate;
        return false;
    }

    // Strip whitespace
    std::string ver = resp.body;
    while (!ver.empty() && (ver.back() == '\n' || ver.back() == '\r' || ver.back() == ' '))
        ver.pop_back();

    if (ver.empty() || ver == "0") {
        m_status = Status::UpToDate;
        return false;
    }

    // Response contains the new version string; non-empty means update available.
    m_latestVersion = ver;

    // The download URL pattern from binary: https://www.vape.gg/app-auth/proceed/%s
    // The update.php response body is used to build it. For reconstruction, use same host.
    m_downloadUrl = "https://www.vape.gg/download/" + ver + "/VapeLite.exe";

    m_status = Status::Available;
    return true;
}

void UpdateChecker::startDownload(const std::string& destPath,
                                  std::function<void(size_t, size_t)> onProgress) {
    m_status = Status::Downloading;
    m_bytesDownloaded = 0;
    m_totalBytes = 0;

    std::thread([this, destPath, onProgress]() {
        // Parse URL into host + path for WinHTTP streaming download
        URL_COMPONENTSW uc = {};
        uc.dwStructSize = sizeof(uc);
        wchar_t host[256] = {}, path[1024] = {};
        uc.lpszHostName    = host; uc.dwHostNameLength    = 256;
        uc.lpszUrlPath     = path; uc.dwUrlPathLength     = 1024;

        std::wstring wurl(m_downloadUrl.begin(), m_downloadUrl.end());
        if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) {
            m_status = Status::Error;
            return;
        }

        HINTERNET hSession = WinHttpOpen(L"VapeLite/1.0",
                                          WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                          WINHTTP_NO_PROXY_NAME,
                                          WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSession) { m_status = Status::Error; return; }

        HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
        if (!hConnect) { WinHttpCloseHandle(hSession); m_status = Status::Error; return; }

        DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", path,
                                             nullptr, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
        if (!hReq || !WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                          WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !WinHttpReceiveResponse(hReq, nullptr)) {
            if (hReq) WinHttpCloseHandle(hReq);
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            m_status = Status::Error;
            return;
        }

        // Get Content-Length
        DWORD contentLen = 0;
        DWORD bufLen = sizeof(contentLen);
        WinHttpQueryHeaders(hReq,
            WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &contentLen, &bufLen, WINHTTP_NO_HEADER_INDEX);
        m_totalBytes = contentLen;

        std::ofstream out(destPath, std::ios::binary);
        if (!out) {
            WinHttpCloseHandle(hReq);
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            m_status = Status::Error;
            return;
        }

        char buf[8192];
        DWORD read = 0;
        while (WinHttpReadData(hReq, buf, sizeof(buf), &read) && read > 0) {
            out.write(buf, read);
            m_bytesDownloaded += read;
            if (onProgress) onProgress(m_bytesDownloaded.load(), m_totalBytes.load());
        }
        out.close();

        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);

        m_status = (m_bytesDownloaded > 0) ? Status::Complete : Status::Error;
    }).detach();
}
