#pragma once

#include <string>

bool ComputeFileSha256Hex(const std::wstring& filePath, std::string& outHexLower);

bool ParseExpectedSha256(
    const std::string& sumsContent,
    const std::string& targetFileName,
    std::string& outHexLower);

bool VerifyFileAgainstSha256Sums(
    const std::wstring& filePath,
    const std::string& sumsContent,
    const std::string& targetFileName);
