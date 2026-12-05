#pragma once
#include <string>
#include <functional>
#include <atomic>

// Update check against http://www.vape.gg/update.php?us=1
// Response format (observed from binary): plain-text version string or empty if up-to-date.
// Download uses a streaming HTTP GET; progress is reported via callback.
class UpdateChecker {
public:
    static UpdateChecker& get();

    enum class Status { UpToDate, Available, Downloading, Complete, Error };

    Status getStatus() const { return m_status; }
    const std::string& getLatestVersion() const { return m_latestVersion; }

    // Returns true if a newer version is available.
    bool check();

    // Begins async download; calls onProgress(bytesDownloaded, totalBytes) periodically.
    void startDownload(const std::string& destPath,
                       std::function<void(size_t, size_t)> onProgress = nullptr);

    size_t getBytesDownloaded() const { return m_bytesDownloaded.load(); }
    size_t getTotalBytes()      const { return m_totalBytes.load(); }

private:
    UpdateChecker() = default;

    std::atomic<Status> m_status      = { Status::UpToDate };
    std::string         m_latestVersion;
    std::string         m_downloadUrl;

    std::atomic<size_t> m_bytesDownloaded = { 0 };
    std::atomic<size_t> m_totalBytes      = { 0 };
};
