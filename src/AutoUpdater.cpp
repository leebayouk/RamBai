#include "AutoUpdater.h"
#include "UpdateVerifier.h"
#include "version.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

#pragma comment(lib, "winhttp.lib")

namespace {

constexpr size_t kMaxTextAssetBytes = 64 * 1024;

struct WinHttpHandle {
    HINTERNET h = nullptr;
    WinHttpHandle() = default;
    explicit WinHttpHandle(HINTERNET handle) : h(handle) {}
    ~WinHttpHandle() { if (h) WinHttpCloseHandle(h); }
    WinHttpHandle(const WinHttpHandle&) = delete;
    WinHttpHandle& operator=(const WinHttpHandle&) = delete;
    WinHttpHandle(WinHttpHandle&& other) noexcept : h(other.h) { other.h = nullptr; }
    WinHttpHandle& operator=(WinHttpHandle&& other) noexcept {
        if (this != &other) {
            if (h) WinHttpCloseHandle(h);
            h = other.h;
            other.h = nullptr;
        }
        return *this;
    }
    operator HINTERNET() const { return h; }
    explicit operator bool() const { return h != nullptr; }
};

struct SemVer {
    int major = 0;
    int minor = 0;
    int patch = 0;
};

bool ParseSemVer(const std::string& raw, SemVer& out) {
    const char* p = raw.c_str();
    if (*p == 'v' || *p == 'V') ++p;
    return std::sscanf(p, "%d.%d.%d", &out.major, &out.minor, &out.patch) == 3;
}

bool IsNewerVersion(const std::string& latest, const std::string& current) {
    SemVer a{}, b{};
    if (!ParseSemVer(latest, a) || !ParseSemVer(current, b)) return false;
    if (a.major != b.major) return a.major > b.major;
    if (a.minor != b.minor) return a.minor > b.minor;
    return a.patch > b.patch;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

std::string ExtractJsonString(const std::string& json, const char* key, size_t searchFrom = 0, size_t* nextPos = nullptr) {
    const std::string pattern = std::string("\"") + key + "\"";
    size_t pos = json.find(pattern, searchFrom);
    if (pos == std::string::npos) return {};

    pos = json.find(':', pos + pattern.size());
    if (pos == std::string::npos) return {};

    const size_t openQuote = json.find('"', pos + 1);
    if (openQuote == std::string::npos) return {};

    const size_t closeQuote = json.find('"', openQuote + 1);
    if (closeQuote == std::string::npos) return {};

    if (nextPos) *nextPos = closeQuote + 1;
    return json.substr(openQuote + 1, closeQuote - openQuote - 1);
}

std::string ExtractFileNameFromUrl(std::string url) {
    const size_t query = url.find_first_of("?#");
    if (query != std::string::npos) {
        url.erase(query);
    }
    const size_t slash = url.find_last_of('/');
    if (slash != std::string::npos) {
        url.erase(0, slash + 1);
    }
    return url;
}

bool EndsWith(const std::string& value, const std::string& suffix) {
    return value.size() >= suffix.size() &&
           value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::wstring GetCurrentExePath() {
    wchar_t buf[MAX_PATH * 2]{};
    const DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return std::wstring(buf, len);
}

bool OpenHttpGet(
    const std::wstring& url,
    const wchar_t* extraHeaders,
    WinHttpHandle& outSession,
    WinHttpHandle& outConnect,
    WinHttpHandle& outRequest)
{
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]{};
    wchar_t path[2048]{};
    uc.lpszHostName = host;
    uc.dwHostNameLength = static_cast<DWORD>(std::size(host));
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = static_cast<DWORD>(std::size(path));

    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) return false;

    outSession = WinHttpHandle(WinHttpOpen(
        L"RamBai-Updater/" RAMBAI_VERSION_WSTR,
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0));
    if (!outSession) return false;

    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(outSession, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

    outConnect = WinHttpHandle(WinHttpConnect(outSession, host, uc.nPort, 0));
    if (!outConnect) return false;

    const DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    outRequest = WinHttpHandle(WinHttpOpenRequest(
        outConnect, L"GET", path, nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
    if (!outRequest) return false;

    const DWORD headerLen = extraHeaders ? static_cast<DWORD>(-1) : 0;
    if (!WinHttpSendRequest(outRequest, extraHeaders, headerLen, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(outRequest, nullptr)) {
        return false;
    }

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    if (!WinHttpQueryHeaders(outRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX) ||
        statusCode != 200) {
        return false;
    }

    return true;
}

bool RunHiddenProcess(std::wstring cmdLine) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};

    if (!CreateProcessW(nullptr, cmdLine.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return false;
    }

    WaitForSingleObject(pi.hProcess, 30000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return exitCode == 0;
}

} // namespace

void CleanupPreviousBinary() {
    const std::wstring oldPath = GetCurrentExePath() + L".old";
    DeleteFileW(oldPath.c_str());
}

bool CheckForReleaseUpdate(
    const wchar_t* owner,
    const wchar_t* repo,
    const std::string& currentVersion,
    UpdateReleaseInfo& out)
{
    out = UpdateReleaseInfo{};

    const std::wstring apiUrl =
        std::wstring(L"https://api.github.com/repos/") + owner + L"/" + repo + L"/releases/latest";

    std::string body;
    if (!DownloadTextAsset(apiUrl, body)) {
        return false;
    }

    const std::string tag = ExtractJsonString(body, "tag_name");
    if (tag.empty() || !IsNewerVersion(tag, currentVersion)) {
        return true;
    }

    std::string zipUrl;
    std::string zipFileName;
    std::string sumsUrl;

    size_t cursor = 0;
    while (true) {
        const std::string url = ExtractJsonString(body, "browser_download_url", cursor, &cursor);
        if (url.empty()) break;

        const std::string fileName = ExtractFileNameFromUrl(url);
        if (EndsWith(fileName, "-x64.zip")) {
            zipUrl = url;
            zipFileName = fileName;
        } else if (fileName == "SHA256SUMS.txt") {
            sumsUrl = url;
        }
    }

    if (!zipUrl.empty() && !sumsUrl.empty()) {
        out.versionTag = Utf8ToWide(tag);
        out.downloadUrl = Utf8ToWide(zipUrl);
        out.checksumUrl = Utf8ToWide(sumsUrl);
        out.assetFileName = std::move(zipFileName);
        out.hasUpdate = true;
    }

    return true;
}

bool DownloadUpdateAsset(
    const std::wstring& url,
    const std::wstring& destZipPath,
    const ProgressCallback& onProgress)
{
    WinHttpHandle session, connect, request;
    if (!OpenHttpGet(url, nullptr, session, connect, request)) {
        return false;
    }

    uint64_t totalBytes = 0;
    wchar_t lenBuf[32]{};
    DWORD lenSize = sizeof(lenBuf);
    if (WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH,
                            WINHTTP_HEADER_NAME_BY_INDEX, lenBuf, &lenSize, WINHTTP_NO_HEADER_INDEX)) {
        totalBytes = _wcstoui64(lenBuf, nullptr, 10);
    }

    std::ofstream file(destZipPath, std::ios::binary | std::ios::trunc);
    if (!file.is_open()) return false;

    std::vector<char> buffer(32768);
    uint64_t downloaded = 0;
    DWORD avail = 0;

    while (WinHttpQueryDataAvailable(request, &avail) && avail > 0) {
        const DWORD toRead = (avail < buffer.size()) ? avail : static_cast<DWORD>(buffer.size());
        DWORD read = 0;
        if (!WinHttpReadData(request, buffer.data(), toRead, &read) || read == 0) {
            return false;
        }
        file.write(buffer.data(), static_cast<std::streamsize>(read));
        if (!file.good()) return false;

        downloaded += read;
        if (onProgress) {
            onProgress(downloaded, totalBytes);
        }
    }

    file.close();
    return downloaded > 0;
}

bool DownloadTextAsset(
    const std::wstring& url,
    std::string& outContent)
{
    outContent.clear();

    WinHttpHandle session, connect, request;
    if (!OpenHttpGet(url, L"Accept: application/vnd.github+json\r\n", session, connect, request)) {
        return false;
    }

    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(request, &avail) && avail > 0) {
        if (outContent.size() + avail > kMaxTextAssetBytes) {
            outContent.clear();
            return false;
        }
        const size_t offset = outContent.size();
        outContent.resize(offset + avail);
        DWORD read = 0;
        if (!WinHttpReadData(request, outContent.data() + offset, avail, &read)) {
            outContent.clear();
            return false;
        }
        outContent.resize(offset + read);
    }

    return !outContent.empty();
}

bool ApplyZipUpdateAndRestart(const std::wstring& zipPath) {
    namespace fs = std::filesystem;

    const fs::path currentExe = GetCurrentExePath();
    const fs::path exeName = currentExe.filename();
    const fs::path stageDir = fs::temp_directory_path() / L"RamBaiUpdateStage";

    std::error_code ec;
    fs::remove_all(stageDir, ec);
    fs::create_directories(stageDir, ec);

    const std::wstring tarCmd =
        L"tar.exe -xf \"" + zipPath + L"\" -C \"" + stageDir.wstring() + L"\"";
    if (!RunHiddenProcess(tarCmd)) {
        return false;
    }

    const fs::path newExe = stageDir / exeName;
    if (!fs::exists(newExe)) {
        return false;
    }

    const fs::path oldExe = currentExe.wstring() + L".old";
    DeleteFileW(oldExe.c_str());

    if (!MoveFileExW(currentExe.c_str(), oldExe.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        return false;
    }

    if (!MoveFileExW(newExe.c_str(), currentExe.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) {
        MoveFileExW(oldExe.c_str(), currentExe.c_str(), MOVEFILE_REPLACE_EXISTING);
        return false;
    }

    DeleteFileW(zipPath.c_str());
    fs::remove_all(stageDir, ec);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring launchCmd = L"\"" + currentExe.wstring() + L"\"";

    if (CreateProcessW(currentExe.c_str(), launchCmd.data(), nullptr, nullptr,
                       FALSE, 0, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return true;
    }

    return false;
}

bool DownloadVerifyAndApplyUpdate(
    const UpdateReleaseInfo& info,
    const ProgressCallback& onProgress)
{
    if (!info.hasUpdate ||
        info.downloadUrl.empty() ||
        info.checksumUrl.empty() ||
        info.assetFileName.empty()) {
        return false;
    }

    const std::wstring zipPath =
        (std::filesystem::temp_directory_path() / Utf8ToWide(info.assetFileName)).wstring();

    if (!DownloadUpdateAsset(info.downloadUrl, zipPath, onProgress)) {
        DeleteFileW(zipPath.c_str());
        return false;
    }

    std::string sumsContent;
    if (!DownloadTextAsset(info.checksumUrl, sumsContent)) {
        DeleteFileW(zipPath.c_str());
        return false;
    }

    if (!VerifyFileAgainstSha256Sums(zipPath, sumsContent, info.assetFileName)) {
        DeleteFileW(zipPath.c_str());
        return false;
    }

    if (!ApplyZipUpdateAndRestart(zipPath)) {
        DeleteFileW(zipPath.c_str());
        return false;
    }

    return true;
}
