#pragma once

#include <cstdint>
#include <functional>
#include <string>

struct UpdateReleaseInfo {
    std::wstring versionTag;
    std::wstring downloadUrl;
    std::wstring checksumUrl;
    std::string assetFileName;
    bool hasUpdate = false;
};

using ProgressCallback = std::function<void(uint64_t downloaded, uint64_t total)>;

void CleanupPreviousBinary();

bool CheckForReleaseUpdate(
    const wchar_t* owner,
    const wchar_t* repo,
    const std::string& currentVersion,
    UpdateReleaseInfo& out);

bool DownloadUpdateAsset(
    const std::wstring& url,
    const std::wstring& destZipPath,
    const ProgressCallback& onProgress);

bool DownloadTextAsset(
    const std::wstring& url,
    std::string& outContent);

bool ApplyZipUpdateAndRestart(const std::wstring& zipPath);

bool DownloadVerifyAndApplyUpdate(
    const UpdateReleaseInfo& info,
    const ProgressCallback& onProgress);
