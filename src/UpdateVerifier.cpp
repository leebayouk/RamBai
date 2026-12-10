#include "UpdateVerifier.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <sstream>
#include <vector>

#pragma comment(lib, "bcrypt.lib")

namespace {

inline bool NtOk(NTSTATUS status) {
    return status >= 0;
}

struct BcryptAlgHandle {
    BCRYPT_ALG_HANDLE h = nullptr;
    ~BcryptAlgHandle() {
        if (h) BCryptCloseAlgorithmProvider(h, 0);
    }
};

struct BcryptHashHandle {
    BCRYPT_HASH_HANDLE h = nullptr;
    ~BcryptHashHandle() {
        if (h) BCryptDestroyHash(h);
    }
};

std::string ToLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string TrimAscii(std::string s) {
    auto isWs = [](unsigned char c) { return std::isspace(c) != 0; };
    while (!s.empty() && isWs(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && isWs(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

std::string BaseNameLower(std::string name) {
    const size_t slash = name.find_last_of("\\/");
    if (slash != std::string::npos) {
        name.erase(0, slash + 1);
    }
    return ToLowerAscii(std::move(name));
}

bool IsValidSha256Hex(const std::string& s) {
    if (s.size() != 64) return false;
    return std::all_of(s.begin(), s.end(),
        [](unsigned char c) { return std::isxdigit(c) != 0; });
}

bool ConstantTimeEquals(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    }
    return diff == 0;
}

} // namespace

bool ComputeFileSha256Hex(const std::wstring& filePath, std::string& outHexLower) {
    outHexLower.clear();

    std::ifstream file(filePath, std::ios::binary);
    if (!file.is_open()) return false;

    BcryptAlgHandle alg;
    if (!NtOk(BCryptOpenAlgorithmProvider(&alg.h, BCRYPT_SHA256_ALGORITHM, nullptr, 0))) {
        return false;
    }

    DWORD objLen = 0;
    DWORD hashLen = 0;
    DWORD cbData = 0;
    if (!NtOk(BCryptGetProperty(alg.h, BCRYPT_OBJECT_LENGTH,
                                reinterpret_cast<PUCHAR>(&objLen), sizeof(objLen), &cbData, 0)) ||
        !NtOk(BCryptGetProperty(alg.h, BCRYPT_HASH_LENGTH,
                                reinterpret_cast<PUCHAR>(&hashLen), sizeof(hashLen), &cbData, 0)) ||
        hashLen != 32) {
        return false;
    }

    std::vector<UCHAR> hashObject(objLen);
    BcryptHashHandle hash;
    if (!NtOk(BCryptCreateHash(alg.h, &hash.h, hashObject.data(), objLen, nullptr, 0, 0))) {
        return false;
    }

    std::vector<UCHAR> buffer(65536);
    while (file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size())) ||
           file.gcount() > 0) {
        const ULONG bytesRead = static_cast<ULONG>(file.gcount());
        if (!NtOk(BCryptHashData(hash.h, buffer.data(), bytesRead, 0))) {
            return false;
        }
    }

    if (file.bad()) return false;

    std::array<UCHAR, 32> digest{};
    if (!NtOk(BCryptFinishHash(hash.h, digest.data(), static_cast<ULONG>(digest.size()), 0))) {
        return false;
    }

    static constexpr char kHex[] = "0123456789abcdef";
    outHexLower.resize(64);
    for (size_t i = 0; i < digest.size(); ++i) {
        outHexLower[i * 2]     = kHex[digest[i] >> 4];
        outHexLower[i * 2 + 1] = kHex[digest[i] & 0x0F];
    }

    return true;
}

bool ParseExpectedSha256(
    const std::string& sumsContent,
    const std::string& targetFileName,
    std::string& outHexLower)
{
    outHexLower.clear();
    const std::string target = BaseNameLower(targetFileName);
    if (target.empty()) return false;

    std::istringstream stream(sumsContent);
    std::string line;
    bool firstLine = true;

    while (std::getline(stream, line)) {
        if (firstLine) {
            firstLine = false;
            if (line.size() >= 3 &&
                static_cast<unsigned char>(line[0]) == 0xEF &&
                static_cast<unsigned char>(line[1]) == 0xBB &&
                static_cast<unsigned char>(line[2]) == 0xBF) {
                line.erase(0, 3);
            }
        }

        line = TrimAscii(std::move(line));
        if (line.empty() || line[0] == '#') continue;

        const size_t sep = line.find_first_of(" \t");
        if (sep == std::string::npos) continue;

        std::string hash = ToLowerAscii(line.substr(0, sep));
        if (!IsValidSha256Hex(hash)) continue;

        std::string filePart = TrimAscii(line.substr(sep + 1));
        if (!filePart.empty() && filePart.front() == '*') {
            filePart.erase(filePart.begin());
        }

        if (BaseNameLower(std::move(filePart)) == target) {
            outHexLower = std::move(hash);
            return true;
        }
    }

    return false;
}

bool VerifyFileAgainstSha256Sums(
    const std::wstring& filePath,
    const std::string& sumsContent,
    const std::string& targetFileName)
{
    std::string expected;
    if (!ParseExpectedSha256(sumsContent, targetFileName, expected)) {
        return false;
    }

    std::string actual;
    if (!ComputeFileSha256Hex(filePath, actual)) {
        return false;
    }

    return ConstantTimeEquals(actual, expected);
}
