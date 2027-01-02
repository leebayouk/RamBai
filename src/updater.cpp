#include "updater.hpp"

#include "version.hpp"

#include <winhttp.h>
#include <bcrypt.h>

#include <algorithm>
#include <cctype>
#include <compare>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <string_view>
#include <vector>

namespace rambai {

namespace {

struct SemVer {
    uint16_t major = 0;
    uint16_t minor = 0;
    uint16_t patch = 0;

    auto operator<=>(const SemVer&) const = default;
};

class UniqueWinHttp {
public:
    UniqueWinHttp() noexcept = default;
    explicit UniqueWinHttp(HINTERNET h) noexcept : h_(h) {}
    ~UniqueWinHttp() noexcept {
        if (h_) {
            WinHttpCloseHandle(h_);
        }
    }

    UniqueWinHttp(const UniqueWinHttp&) = delete;
    UniqueWinHttp& operator=(const UniqueWinHttp&) = delete;

    [[nodiscard]] HINTERNET get() const noexcept { return h_; }
    explicit operator bool() const noexcept { return h_ != nullptr; }

private:
    HINTERNET h_ = nullptr;
};

std::wstring get_executable_path() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) {
            return {};
        }
        if (len < buf.size()) {
            buf.resize(len);
            return buf;
        }
        if (buf.size() >= 32768) {
            return {};
        }
        buf.resize(buf.size() * 2);
    }
}

bool move_file_with_retry(const std::wstring& src, const std::wstring& dst, int attempts = 8, DWORD delay_ms = 120) noexcept {
    for (int i = 0; i < attempts; ++i) {
        if (MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return true;
        }
        const DWORD err = GetLastError();
        if (err != ERROR_SHARING_VIOLATION && err != ERROR_ACCESS_DENIED && err != ERROR_LOCK_VIOLATION) {
            return false;
        }
        Sleep(delay_ms);
    }
    return false;
}

bool delete_file_with_retry(const std::wstring& path, int attempts = 8, DWORD delay_ms = 100) noexcept {
    for (int i = 0; i < attempts; ++i) {
        if (DeleteFileW(path.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND) {
            return true;
        }
        Sleep(delay_ms);
    }
    return false;
}

std::wstring utf8_to_wide(std::string_view s) {
    if (s.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0
    );
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::string ascii_lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

std::optional<SemVer> parse_semver(std::string_view tag) {
    if (!tag.empty() && (tag.front() == 'v' || tag.front() == 'V')) {
        tag.remove_prefix(1);
    }
    uint32_t parts[3]{0, 0, 0};
    int idx = 0;
    bool has_digit = false;

    for (char c : tag) {
        if (c >= '0' && c <= '9') {
            has_digit = true;
            parts[idx] = parts[idx] * 10u + static_cast<uint32_t>(c - '0');
            if (parts[idx] > 65535u) {
                return std::nullopt;
            }
        } else if (c == '.' && idx < 2) {
            if (!has_digit) {
                return std::nullopt;
            }
            ++idx;
            has_digit = false;
        } else if (c == '-' || c == '+') {
            break;
        } else {
            return std::nullopt;
        }
    }

    if (!has_digit) {
        return std::nullopt;
    }

    return SemVer{
        static_cast<uint16_t>(parts[0]),
        static_cast<uint16_t>(parts[1]),
        static_cast<uint16_t>(parts[2])
    };
}

bool read_json_string(std::string_view json, size_t start_quote, std::string& out, size_t& end_pos) {
    if (start_quote >= json.size() || json[start_quote] != '"') {
        return false;
    }
    out.clear();
    size_t i = start_quote + 1;
    while (i < json.size()) {
        const char c = json[i++];
        if (c == '"') {
            end_pos = i;
            return true;
        }
        if (c == '\\' && i < json.size()) {
            const char esc = json[i++];
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                default: out.push_back(esc); break;
            }
        } else {
            out.push_back(c);
        }
    }
    return false;
}

std::optional<std::string> extract_json_field(std::string_view json, std::string_view key, size_t from_pos = 0) {
    const std::string needle = std::string("\"") + std::string(key) + "\"";
    size_t pos = from_pos;
    while ((pos = json.find(needle, pos)) != std::string_view::npos) {
        pos += needle.size();
        while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
            ++pos;
        }
        if (pos >= json.size() || json[pos] != ':') {
            continue;
        }
        ++pos;
        while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
            ++pos;
        }
        std::string val;
        size_t end_pos = 0;
        if (read_json_string(json, pos, val, end_pos)) {
            return val;
        }
    }
    return std::nullopt;
}

std::optional<std::string> find_asset_url(std::string_view json, std::string_view asset_name_lower) {
    const std::string key = "\"browser_download_url\"";
    size_t pos = 0;
    while ((pos = json.find(key, pos)) != std::string_view::npos) {
        pos += key.size();
        while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
            ++pos;
        }
        if (pos >= json.size() || json[pos] != ':') {
            continue;
        }
        ++pos;
        while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
            ++pos;
        }
        std::string url;
        size_t end_pos = 0;
        if (read_json_string(json, pos, url, end_pos)) {
            pos = end_pos;
            const std::string low = ascii_lower(url);
            const std::string suffix = "/" + std::string(asset_name_lower);
            if (low.starts_with("https://") &&
                low.size() >= suffix.size() &&
                low.compare(low.size() - suffix.size(), suffix.size(), suffix) == 0) {
                return url;
            }
        }
    }
    return std::nullopt;
}

bool http_get_bytes(
    const std::wstring& url,
    bool github_api_headers,
    size_t max_bytes,
    std::string& out_body,
    std::wstring& out_error
) {
    out_body.clear();
    out_error.clear();

    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    std::wstring host(256, L'\0');
    std::wstring path(4096, L'\0');
    uc.lpszHostName = host.data();
    uc.dwHostNameLength = static_cast<DWORD>(host.size());
    uc.lpszUrlPath = path.data();
    uc.dwUrlPathLength = static_cast<DWORD>(path.size());

    if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &uc)) {
        out_error = L"Invalid update address";
        return false;
    }
    if (uc.nScheme != INTERNET_SCHEME_HTTPS) {
        out_error = L"Blocked non-HTTPS address";
        return false;
    }
    host.resize(uc.dwHostNameLength);
    path.resize(uc.dwUrlPathLength);

    const std::wstring ua = std::format(L"{}/{}", kAppName, kAppVersionW);
    UniqueWinHttp session(WinHttpOpen(
        ua.c_str(),
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0
    ));
    if (!session) {
        out_error = L"WinHTTP initialization failed";
        return false;
    }

    WinHttpSetTimeouts(session.get(), 8000, 8000, 10000, 25000);

    DWORD secure_protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
    secure_protocols |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
    if (!WinHttpSetOption(
            session.get(),
            WINHTTP_OPTION_SECURE_PROTOCOLS,
            &secure_protocols,
            sizeof(secure_protocols)
        )) {
        DWORD tls12_only = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        WinHttpSetOption(
            session.get(),
            WINHTTP_OPTION_SECURE_PROTOCOLS,
            &tls12_only,
            sizeof(tls12_only)
        );
    }

    UniqueWinHttp connect(WinHttpConnect(session.get(), host.c_str(), uc.nPort, 0));
    if (!connect) {
        out_error = L"Connection failed";
        return false;
    }

    UniqueWinHttp request(WinHttpOpenRequest(
        connect.get(),
        L"GET",
        path.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE
    ));
    if (!request) {
        out_error = L"Request creation failed";
        return false;
    }

    DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(
        request.get(),
        WINHTTP_OPTION_REDIRECT_POLICY,
        &redirect_policy,
        sizeof(redirect_policy)
    );

    if (github_api_headers) {
#ifdef WINHTTP_OPTION_DECOMPRESSION
        DWORD decomp = WINHTTP_DECOMPRESSION_FLAG_ALL;
        WinHttpSetOption(request.get(), WINHTTP_OPTION_DECOMPRESSION, &decomp, sizeof(decomp));
#endif
        WinHttpAddRequestHeaders(
            request.get(),
            L"Accept: application/vnd.github+json\r\n",
            static_cast<DWORD>(-1L),
            WINHTTP_ADDREQ_FLAG_ADD
        );
    }

    if (!WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.get(), nullptr)) {
        out_error = L"Network request failed";
        return false;
    }

    DWORD status_code = 0;
    DWORD status_len = sizeof(status_code);
    if (!WinHttpQueryHeaders(
            request.get(),
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &status_code,
            &status_len,
            WINHTTP_NO_HEADER_INDEX
        ) ||
        status_code != 200) {
        out_error = std::format(L"Server returned status {}", status_code);
        return false;
    }

    DWORD content_len = 0;
    DWORD cl_size = sizeof(content_len);
    if (WinHttpQueryHeaders(
            request.get(),
            WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &content_len,
            &cl_size,
            WINHTTP_NO_HEADER_INDEX
        ) &&
        content_len > 0) {
        if (content_len > max_bytes) {
            out_error = L"Payload exceeded size limit";
            return false;
        }
        out_body.reserve(content_len);
    }

    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(request.get(), &avail)) {
            out_error = L"Read error";
            return false;
        }
        if (avail == 0) {
            break;
        }
        if (out_body.size() + avail > max_bytes) {
            out_error = L"Payload exceeded size limit";
            return false;
        }
        const size_t offset = out_body.size();
        out_body.resize(offset + avail);
        DWORD read = 0;
        if (!WinHttpReadData(request.get(), out_body.data() + offset, avail, &read)) {
            out_error = L"Download interrupted";
            return false;
        }
        out_body.resize(offset + read);
        if (read == 0) {
            break;
        }
    }

    return true;
}

struct ScopedBcryptAlg {
    BCRYPT_ALG_HANDLE h = nullptr;
    ~ScopedBcryptAlg() noexcept {
        if (h) {
            BCryptCloseAlgorithmProvider(h, 0);
        }
    }
};

struct ScopedBcryptHash {
    BCRYPT_HASH_HANDLE h = nullptr;
    ~ScopedBcryptHash() noexcept {
        if (h) {
            BCryptDestroyHash(h);
        }
    }
};

bool is_valid_repo_slug(std::wstring_view repo) noexcept {
    const size_t slash = repo.find(L'/');
    if (slash == std::wstring_view::npos || slash == 0 || slash + 1 >= repo.size()) {
        return false;
    }
    if (repo.find(L'/', slash + 1) != std::wstring_view::npos) {
        return false;
    }
    for (wchar_t ch : repo) {
        if (ch == L'/') {
            continue;
        }
        const bool ok =
            (ch >= L'a' && ch <= L'z') ||
            (ch >= L'A' && ch <= L'Z') ||
            (ch >= L'0' && ch <= L'9') ||
            ch == L'-' || ch == L'_' || ch == L'.';
        if (!ok) {
            return false;
        }
    }
    return true;
}

bool compute_sha256_hex(const std::string& data, std::string& out_hex) {
    out_hex.clear();
    ScopedBcryptAlg alg{};
    if (BCryptOpenAlgorithmProvider(&alg.h, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) {
        return false;
    }

    DWORD obj_len = 0;
    DWORD hash_len = 0;
    DWORD res_len = 0;
    if (BCryptGetProperty(alg.h, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&obj_len), sizeof(obj_len), &res_len, 0) < 0 ||
        BCryptGetProperty(alg.h, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hash_len), sizeof(hash_len), &res_len, 0) < 0 ||
        hash_len != 32) {
        return false;
    }

    std::vector<UCHAR> hash_obj(obj_len);
    std::vector<UCHAR> digest(hash_len);

    ScopedBcryptHash hash{};
    if (BCryptCreateHash(alg.h, &hash.h, hash_obj.data(), obj_len, nullptr, 0, 0) < 0 ||
        BCryptHashData(hash.h, const_cast<PUCHAR>(reinterpret_cast<const UCHAR*>(data.data())), static_cast<ULONG>(data.size()), 0) < 0 ||
        BCryptFinishHash(hash.h, digest.data(), hash_len, 0) < 0) {
        return false;
    }

    static constexpr char kHex[] = "0123456789abcdef";
    out_hex.reserve(64);
    for (UCHAR b : digest) {
        out_hex.push_back(kHex[(b >> 4) & 0x0Fu]);
        out_hex.push_back(kHex[b & 0x0Fu]);
    }
    return true;
}

bool validate_pe_image(const std::string& bytes) {
    if (bytes.size() < 32768) {
        return false;
    }
    if (bytes[0] != 'M' || bytes[1] != 'Z') {
        return false;
    }
    uint32_t pe_offset = 0;
    std::memcpy(&pe_offset, bytes.data() + 0x3C, sizeof(pe_offset));
    if (pe_offset < 0x40 || static_cast<size_t>(pe_offset) + 4 > bytes.size()) {
        return false;
    }
    return std::memcmp(bytes.data() + pe_offset, "PE\0\0", 4) == 0;
}

std::optional<std::string> find_expected_sha256(std::string_view sums_text, std::string_view filename_lower) {
    size_t pos = 0;
    while (pos < sums_text.size()) {
        size_t nl = sums_text.find('\n', pos);
        if (nl == std::string_view::npos) {
            nl = sums_text.size();
        }
        std::string_view line = sums_text.substr(pos, nl - pos);
        pos = nl + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
            line.remove_suffix(1);
        }
        if (line.size() < 65 + filename_lower.size()) {
            continue;
        }
        const std::string low = ascii_lower(line);
        if (low[64] != ' ' && low[64] != '\t') {
            continue;
        }
        if (!low.ends_with(filename_lower)) {
            continue;
        }
        const size_t name_start = low.size() - filename_lower.size();
        if (name_start > 64) {
            const char prev = low[name_start - 1];
            if (prev != ' ' && prev != '\t' && prev != '*' && prev != '/' && prev != '\\') {
                continue;
            }
        }
        std::string hash = low.substr(0, 64);
        const bool hex_ok = std::all_of(hash.begin(), hash.end(), [](unsigned char c) {
            return std::isxdigit(c) != 0;
        });
        if (hex_ok) {
            return hash;
        }
    }
    return std::nullopt;
}

}  // namespace

UpdateInfo check_for_update(const std::wstring& github_repo) {
    UpdateInfo info{};
    if (!is_valid_repo_slug(github_repo)) {
        info.error = L"Invalid update repository";
        return info;
    }
    const std::wstring api_url =
        std::format(L"https://api.github.com/repos/{}/releases/latest", github_repo);

    std::string body;
    if (!http_get_bytes(api_url, true, 512 * 1024, body, info.error)) {
        return info;
    }

    const auto tag = extract_json_field(body, "tag_name");
    if (!tag) {
        info.error = L"No release tag found";
        return info;
    }

    const auto latest_ver = parse_semver(*tag);
    if (!latest_ver) {
        info.error = L"Unsupported version tag";
        return info;
    }

    info.success = true;
    info.latest_tag = utf8_to_wide(*tag);

    constexpr SemVer kCurrent{kVersionMajor, kVersionMinor, kVersionPatch};
    if (*latest_ver > kCurrent) {
        const auto exe_url = find_asset_url(body, "rambai.exe");
        if (!exe_url) {
            info.success = false;
            info.error = L"Release is missing RamBai.exe";
            return info;
        }
        info.update_available = true;
        info.exe_url = utf8_to_wide(*exe_url);

        if (const auto sha_url = find_asset_url(body, "sha256sums.txt")) {
            info.sha256_url = utf8_to_wide(*sha_url);
        }
    }

    return info;
}

UpdateInstallResult download_and_install_update(const UpdateInfo& info) {
    UpdateInstallResult res{};
    if (!info.update_available || info.exe_url.empty()) {
        res.message = L"No update is ready";
        return res;
    }

    std::string exe_bytes;
    std::wstring err;
    if (!http_get_bytes(info.exe_url, false, 16 * 1024 * 1024, exe_bytes, err)) {
        res.message = L"Download failed: " + err;
        return res;
    }

    if (!validate_pe_image(exe_bytes)) {
        res.message = L"Downloaded file is not a valid Windows executable";
        return res;
    }

    if (!info.sha256_url.empty()) {
        std::string sums_text;
        std::wstring sums_err;
        if (!http_get_bytes(info.sha256_url, false, 64 * 1024, sums_text, sums_err)) {
            res.message = L"Checksum download failed: " + sums_err;
            return res;
        }
        const auto expected = find_expected_sha256(sums_text, "rambai.exe");
        std::string actual;
        if (!expected || !compute_sha256_hex(exe_bytes, actual) || actual != *expected) {
            res.message = L"SHA-256 checksum verification failed";
            return res;
        }
    }

    const std::wstring cur_exe = get_executable_path();
    if (cur_exe.empty()) {
        res.message = L"Cannot resolve executable path";
        return res;
    }

    const std::wstring new_exe = cur_exe + L".new";
    std::wstring old_exe = cur_exe + L".old";

    {
        std::ofstream out(std::filesystem::path(new_exe), std::ios::binary | std::ios::trunc);
        if (!out) {
            res.message = L"Cannot write staged update file";
            return res;
        }
        out.write(exe_bytes.data(), static_cast<std::streamsize>(exe_bytes.size()));
        out.flush();
        if (!out.good()) {
            res.message = L"Disk write error";
            return res;
        }
    }

    if (!delete_file_with_retry(old_exe, 5, 80)) {
        old_exe = std::format(L"{}.old.{}", cur_exe, GetCurrentProcessId());
    }
    if (!move_file_with_retry(cur_exe, old_exe)) {
        const DWORD move_err = GetLastError();
        DeleteFileW(new_exe.c_str());
        res.message = std::format(L"Cannot stage current executable (err {})", move_err);
        return res;
    }

    if (!move_file_with_retry(new_exe, cur_exe)) {
        const DWORD move_err = GetLastError();
        move_file_with_retry(old_exe, cur_exe);
        DeleteFileW(new_exe.c_str());
        res.message = std::format(L"Cannot replace executable (err {})", move_err);
        return res;
    }

    const std::wstring cmd_template = std::format(L"\"{}\" --cleanup-old {}", cur_exe, GetCurrentProcessId());
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    bool launched = false;
    DWORD launch_err = 0;

    for (int attempt = 0; attempt < 6; ++attempt) {
        std::wstring cmd = cmd_template;
        if (CreateProcessW(
                cur_exe.c_str(),
                cmd.data(),
                nullptr,
                nullptr,
                FALSE,
                0,
                nullptr,
                nullptr,
                &si,
                &pi
            )) {
            launched = true;
            break;
        }
        launch_err = GetLastError();
        if (launch_err != ERROR_SHARING_VIOLATION && launch_err != ERROR_ACCESS_DENIED) {
            break;
        }
        Sleep(150);
    }

    if (!launched) {
        move_file_with_retry(cur_exe, new_exe);
        move_file_with_retry(old_exe, cur_exe);
        DeleteFileW(new_exe.c_str());
        res.message = std::format(L"Failed to launch updated RamBai (err {})", launch_err);
        return res;
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    res.success = true;
    res.message = L"Restarting into " + info.latest_tag;
    return res;
}

void cleanup_stale_update_files(DWORD previous_pid) noexcept {
    if (previous_pid != 0 && previous_pid != GetCurrentProcessId()) {
        if (HANDLE prev = OpenProcess(SYNCHRONIZE, FALSE, previous_pid)) {
            WaitForSingleObject(prev, 5000);
            CloseHandle(prev);
        }
    }

    const std::wstring cur_exe = get_executable_path();
    if (cur_exe.empty()) {
        return;
    }

    const std::wstring old_exe = cur_exe + L".old";
    const std::wstring new_exe = cur_exe + L".new";

    delete_file_with_retry(old_exe, 15, 100);
    delete_file_with_retry(new_exe, 5, 80);

    const std::wstring pattern = cur_exe + L".old.*";
    WIN32_FIND_DATAW fd{};
    HANDLE find_h = FindFirstFileW(pattern.c_str(), &fd);
    if (find_h != INVALID_HANDLE_VALUE) {
        const std::filesystem::path dir = std::filesystem::path(cur_exe).parent_path();
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                delete_file_with_retry((dir / fd.cFileName).wstring(), 3, 50);
            }
        } while (FindNextFileW(find_h, &fd));
        FindClose(find_h);
    }
}

}  // namespace rambai
