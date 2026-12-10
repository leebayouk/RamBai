#include "GamingSafetyConfig.h"
#include "MemoryBarAnimator.h"
#include "MemoryQuery.h"
#include "TrayTooltipFormatter.h"
#include "UpdateVerifier.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {

int gPassed = 0;
int gFailed = 0;

#define CHECK(expr)                                                                 \
    do {                                                                            \
        if (expr) {                                                                 \
            ++gPassed;                                                              \
        } else {                                                                    \
            ++gFailed;                                                              \
            std::fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, #expr);  \
        }                                                                           \
    } while (0)

struct TempFileGuard {
    std::filesystem::path path;
    ~TempFileGuard() {
        std::error_code ec;
        std::filesystem::remove(path, ec);
        std::filesystem::path tmp = path;
        tmp += L".tmp";
        std::filesystem::remove(tmp, ec);
    }
};

std::filesystem::path MakeTempFilePath(const wchar_t* tag, const wchar_t* ext) {
    const DWORD pid = GetCurrentProcessId();
    return std::filesystem::temp_directory_path() /
           (L"rambai_test_" + std::to_wstring(pid) + L"_" + tag + ext);
}

std::filesystem::path MakeTempIniPath(const wchar_t* tag) {
    return MakeTempFilePath(tag, L".ini");
}

void TestConfigNormalization() {
    CHECK(GamingSafetyConfig::NormalizeProcessName(L"  VALORANT.EXE  ") == L"valorant.exe");
    CHECK(GamingSafetyConfig::NormalizeProcessName(L"C:\\Riot Games\\VALORANT\\VALORANT-Win64-Shipping.exe")
          == L"valorant-win64-shipping.exe");
    CHECK(GamingSafetyConfig::NormalizeProcessName(L"D:/Steam/steamapps/common/Geometry Dash/GeometryDash.exe")
          == L"geometrydash.exe");
    CHECK(GamingSafetyConfig::NormalizeProcessName(L"   \t  ").empty());

    GamingSafetyConfig cfg;
    cfg.excludedProcesses = {
        L"CS2.exe",
        L"  C:\\Games\\cs2.exe ",
        L"   ",
        L"GeometryDash.exe",
        L"geometrydash.exe"
    };
    cfg.RebuildSet();

    CHECK(cfg.excludedProcesses.size() == 2);
    CHECK(cfg.excludedSet.size() == 2);
    CHECK(cfg.excludedProcesses[0] == L"cs2.exe");
    CHECK(cfg.excludedProcesses[1] == L"geometrydash.exe");
    CHECK(cfg.excludedSet.count(L"cs2.exe") == 1);
    CHECK(cfg.excludedSet.count(L"geometrydash.exe") == 1);
}

void TestConfigLoadSaveRoundTrip() {
    TempFileGuard missingGuard{ MakeTempIniPath(L"missing") };
    const GamingSafetyConfig defaults = ConfigCodec::LoadGamingSafetyConfig(missingGuard.path);
    CHECK(defaults.enabled == true);
    CHECK(defaults.pauseOnFullscreen == true);
    CHECK(defaults.cooldownSeconds == 20);
    CHECK(!defaults.excludedProcesses.empty());
    CHECK(defaults.excludedSet.size() == defaults.excludedProcesses.size());

    TempFileGuard roundTripGuard{ MakeTempIniPath(L"roundtrip") };
    {
        std::ofstream seed(roundTripGuard.path, std::ios::binary | std::ios::trunc);
        seed << "[General]\r\n";
        seed << "auto_clean_interval=300\r\n";
    }

    GamingSafetyConfig toSave;
    toSave.enabled = false;
    toSave.pauseOnFullscreen = false;
    toSave.cooldownSeconds = 999;
    toSave.excludedProcesses = { L"C:\\Bin\\GameA.EXE", L"gamea.exe", L"GameB.exe" };

    CHECK(ConfigCodec::SaveGamingSafetyConfig(roundTripGuard.path, toSave));

    const GamingSafetyConfig loaded = ConfigCodec::LoadGamingSafetyConfig(roundTripGuard.path);
    CHECK(loaded.enabled == false);
    CHECK(loaded.pauseOnFullscreen == false);
    CHECK(loaded.cooldownSeconds == 300);
    CHECK(loaded.excludedProcesses.size() == 2);
    CHECK(loaded.excludedProcesses[0] == L"gamea.exe");
    CHECK(loaded.excludedProcesses[1] == L"gameb.exe");

    std::ifstream raw(roundTripGuard.path, std::ios::binary);
    const std::string content((std::istreambuf_iterator<char>(raw)), std::istreambuf_iterator<char>());
    raw.close();
    CHECK(content.find("[General]") != std::string::npos);
    CHECK(content.find("auto_clean_interval=300") != std::string::npos);

    GamingSafetyConfig emptyList = loaded;
    emptyList.excludedProcesses.clear();
    CHECK(ConfigCodec::SaveGamingSafetyConfig(roundTripGuard.path, emptyList));

    const GamingSafetyConfig reloadedEmpty = ConfigCodec::LoadGamingSafetyConfig(roundTripGuard.path);
    CHECK(reloadedEmpty.excludedProcesses.empty());
    CHECK(reloadedEmpty.excludedSet.empty());
}

void TestMemoryBarAnimator() {
    constexpr uint64_t kTotal = 16ULL * 1024 * 1024 * 1024;
    const MemorySnapshot initial{ kTotal, 8ULL << 30, 6ULL << 30, 2ULL << 30, true };
    const MemorySnapshot cleaned{ kTotal, 8ULL << 30, 1ULL << 30, 7ULL << 30, true };

    MemoryBarAnimator anim;

    anim.SetTarget(initial, 0.20);
    CHECK(!anim.IsAnimating());
    CHECK(anim.Current().standbyBytes == initial.standbyBytes);
    CHECK(anim.Current().freeBytes == initial.freeBytes);

    anim.SetTarget(initial, 0.20);
    CHECK(!anim.IsAnimating());

    anim.SetTarget(cleaned, 0.15);
    CHECK(anim.IsAnimating());

    Sleep(35);
    const bool stillRunning = anim.Update();
    if (stillRunning) {
        CHECK(anim.Current().standbyBytes < initial.standbyBytes);
        CHECK(anim.Current().standbyBytes > cleaned.standbyBytes);
        CHECK(anim.Current().freeBytes > initial.freeBytes);
        CHECK(anim.Current().freeBytes < cleaned.freeBytes);
    }

    const uint64_t midStandby = anim.Current().standbyBytes;
    const MemorySnapshot rebound{ kTotal, 8ULL << 30, 4ULL << 30, 4ULL << 30, true };
    anim.SetTarget(rebound, 0.12);
    CHECK(anim.IsAnimating());
    CHECK(anim.Current().standbyBytes == midStandby);

    for (int i = 0; i < 30 && anim.IsAnimating(); ++i) {
        Sleep(15);
        anim.Update();
    }

    CHECK(!anim.IsAnimating());
    CHECK(anim.Current().activeBytes == rebound.activeBytes);
    CHECK(anim.Current().standbyBytes == rebound.standbyBytes);
    CHECK(anim.Current().freeBytes == rebound.freeBytes);

    const MemorySnapshot resized{ kTotal * 2, 10ULL << 30, 2ULL << 30, 20ULL << 30, true };
    anim.SetTarget(resized, 0.25);
    CHECK(!anim.IsAnimating());
    CHECK(anim.Current().totalBytes == resized.totalBytes);
}

void TestMemorySnapshotInvariants() {
    MemorySnapshot snap{};
    CHECK(QueryMemorySnapshot(snap));
    CHECK(snap.totalBytes > 0);
    CHECK(snap.activeBytes <= snap.totalBytes);
    CHECK(snap.standbyBytes <= snap.totalBytes);
    CHECK(snap.freeBytes <= snap.totalBytes);
    CHECK(snap.activeBytes + snap.standbyBytes + snap.freeBytes == snap.totalBytes);

    if (!snap.hasDetailedBreakdown) {
        CHECK(snap.standbyBytes == 0);
    }
}

void TestComputeFileSha256Hex() {
    const std::string kEmptyHash =
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";
    const std::string kAbcHash =
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";

    TempFileGuard emptyGuard{ MakeTempFilePath(L"sha_empty", L".bin") };
    {
        std::ofstream f(emptyGuard.path, std::ios::binary | std::ios::trunc);
        CHECK(f.is_open());
    }

    std::string actual;
    CHECK(ComputeFileSha256Hex(emptyGuard.path.wstring(), actual));
    CHECK(actual == kEmptyHash);

    TempFileGuard abcGuard{ MakeTempFilePath(L"sha_abc", L".bin") };
    {
        std::ofstream f(abcGuard.path, std::ios::binary | std::ios::trunc);
        f.write("abc", 3);
    }

    CHECK(ComputeFileSha256Hex(abcGuard.path.wstring(), actual));
    CHECK(actual == kAbcHash);

    TempFileGuard missingGuard{ MakeTempFilePath(L"sha_missing", L".bin") };
    CHECK(!ComputeFileSha256Hex(missingGuard.path.wstring(), actual));
    CHECK(actual.empty());
}

void TestParseExpectedSha256() {
    const std::string kHashA =
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    const std::string kHashB =
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";
    const std::string kHashAUpper =
        "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD";

    const std::string sums =
        "\xEF\xBB\xBF" + kHashAUpper + "  RamBai-v1.5.1-x64.zip\r\n"
        "# comment line\r\n"
        "not_a_valid_hash  RamBai-v1.5.1-x64.zip\r\n"
        "short123  Other.zip\r\n"
        + kHashB + " *dist/RamBai-v1.5.1-portable.zip\n";

    std::string parsed;
    CHECK(ParseExpectedSha256(sums, "rambai-v1.5.1-x64.zip", parsed));
    CHECK(parsed == kHashA);

    CHECK(ParseExpectedSha256(sums, "RamBai-v1.5.1-portable.zip", parsed));
    CHECK(parsed == kHashB);

    CHECK(ParseExpectedSha256(sums, "C:\\Temp\\RamBai-v1.5.1-x64.zip", parsed));
    CHECK(parsed == kHashA);

    CHECK(!ParseExpectedSha256(sums, "RamBai-v1.5.0-x64.zip", parsed));
    CHECK(parsed.empty());
    CHECK(!ParseExpectedSha256(sums, "", parsed));
    CHECK(!ParseExpectedSha256("", "RamBai-v1.5.1-x64.zip", parsed));
}

void TestVerifyFileAgainstSha256Sums() {
    const std::string kAbcHash =
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    const std::string kWrongHash =
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ae";

    TempFileGuard zipGuard{ MakeTempFilePath(L"verify_pkg", L".zip") };
    {
        std::ofstream f(zipGuard.path, std::ios::binary | std::ios::trunc);
        f.write("abc", 3);
    }

    const std::string validSums =
        "\xEF\xBB\xBF" + kAbcHash + " *RamBai-v1.5.1-x64.zip\r\n";
    CHECK(VerifyFileAgainstSha256Sums(
        zipGuard.path.wstring(), validSums, "RamBai-v1.5.1-x64.zip"));

    const std::string badSums =
        kWrongHash + "  RamBai-v1.5.1-x64.zip\r\n";
    CHECK(!VerifyFileAgainstSha256Sums(
        zipGuard.path.wstring(), badSums, "RamBai-v1.5.1-x64.zip"));

    CHECK(!VerifyFileAgainstSha256Sums(
        zipGuard.path.wstring(), validSums, "RamBai-v1.5.2-x64.zip"));

    TempFileGuard missingGuard{ MakeTempFilePath(L"verify_missing", L".zip") };
    CHECK(!VerifyFileAgainstSha256Sums(
        missingGuard.path.wstring(), validSums, "RamBai-v1.5.1-x64.zip"));
}

void TestTrayTooltipTruncation() {
    CHECK(TruncateTrayText(L"RamBai", 127) == L"RamBai");

    const std::wstring exact127(127, L'A');
    const std::wstring exactResult = TruncateTrayText(exact127, kMaxTrayTooltipChars);
    CHECK(exactResult.size() == 127);
    CHECK(exactResult == exact127);

    const std::wstring over128(128, L'B');
    const std::wstring truncResult = TruncateTrayText(over128, kMaxTrayTooltipChars);
    CHECK(truncResult.size() == 127);
    CHECK(truncResult.substr(124) == L"...");

    CHECK(TruncateTrayText(L"abcdef", 0).empty());
    CHECK(TruncateTrayText(L"abcdef", 2) == L"ab");
    CHECK(TruncateTrayText(L"abcdef", 3) == L"abc");
    CHECK(TruncateTrayText(L"abcdef", 4) == L"a...");

    constexpr uint64_t kTiB = 1024ULL * 1024 * 1024 * 1024;
    const MemorySnapshot hugeSnap{
        256 * kTiB, 128 * kTiB, 64 * kTiB, 64 * kTiB, true
    };
    const GamingSafetyStatus longGame{
        true, PauseReason::ExcludedProcess, L"very-long-executable-name-exceeding-limit.exe", 0
    };
    const std::wstring longTip = FormatTrayTooltip(
        L"1.5.1-beta.build.20261210.release", hugeSnap, longGame, -1);
    CHECK(longTip.size() <= kMaxTrayTooltipChars);
}

void TestTrayTooltipStates() {
    constexpr uint64_t kGiB = 1024ULL * 1024 * 1024;
    const GamingSafetyStatus activeSafety{ false, PauseReason::None, {}, 0 };

    const MemorySnapshot emptySnap{};
    CHECK(FormatTrayTooltip(L"1.5.1", emptySnap, activeSafety) == L"RamBai v1.5.1");

    const MemorySnapshot detailedSnap{
        16 * kGiB,
        static_cast<uint64_t>(9.4 * kGiB),
        static_cast<uint64_t>(4.2 * kGiB),
        static_cast<uint64_t>(2.4 * kGiB),
        true
    };
    const std::wstring detailedTip = FormatTrayTooltip(L"1.5.1", detailedSnap, activeSafety);
    CHECK(detailedTip ==
          L"RamBai v1.5.1\n"
          L"Active: 9.4 GB | Standby: 4.2 GB\n"
          L"Free: 2.4 GB");

    const MemorySnapshot fallbackSnap{
        16 * kGiB,
        static_cast<uint64_t>(9.4 * kGiB),
        0,
        static_cast<uint64_t>(6.6 * kGiB),
        false
    };
    const std::wstring fallbackTip = FormatTrayTooltip(L"1.5.1", fallbackSnap, activeSafety);
    CHECK(fallbackTip ==
          L"RamBai v1.5.1\n"
          L"Active: 9.4 GB | Available: 6.6 GB");

    const GamingSafetyStatus gameSafety{
        true, PauseReason::ExcludedProcess, L"valorant-win64-shipping.exe", 0
    };
    const std::wstring pausedGameTip = FormatTrayTooltip(L"1.5.1", detailedSnap, gameSafety);
    CHECK(pausedGameTip ==
          L"RamBai v1.5.1 (Paused)\n"
          L"Active: 9.4 GB | Standby: 4.2 GB\n"
          L"Game: valorant-win64-shipping.exe");

    const GamingSafetyStatus longNameSafety{
        true, PauseReason::ExcludedProcess, L"super-long-game-binary-name-x64.exe", 0
    };
    const std::wstring longNameTip = FormatTrayTooltip(L"1.5.1", detailedSnap, longNameSafety);
    CHECK(longNameTip.find(L"Game: super-long-game-binary-na...") != std::wstring::npos);

    const GamingSafetyStatus manualSafety{ true, PauseReason::ManualPause, {}, 0 };
    const std::wstring manualTip = FormatTrayTooltip(L"1.5.1", detailedSnap, manualSafety);
    CHECK(manualTip.find(L"RamBai v1.5.1 (Paused)\n") == 0);
    CHECK(manualTip.find(L"Free: 2.4 GB") != std::wstring::npos);

    const GamingSafetyStatus cooldownSafety{
        true, PauseReason::PostGameCooldown, L"cs2.exe", 14
    };
    const std::wstring cooldownTip = FormatTrayTooltip(L"1.5.1", detailedSnap, cooldownSafety);
    CHECK(cooldownTip.find(L"RamBai v1.5.1 (Cooldown 14s)\n") == 0);

    const std::wstring updatingTip = FormatTrayTooltip(L"1.5.1", detailedSnap, gameSafety, 64);
    CHECK(updatingTip.find(L"RamBai v1.5.1 (Updating 64%)\n") == 0);
}

} // namespace

int main() {
    TestConfigNormalization();
    TestConfigLoadSaveRoundTrip();
    TestMemoryBarAnimator();
    TestMemorySnapshotInvariants();
    TestComputeFileSha256Hex();
    TestParseExpectedSha256();
    TestVerifyFileAgainstSha256Sums();
    TestTrayTooltipTruncation();
    TestTrayTooltipStates();

    std::printf("RamBai tests: %d passed, %d failed\n", gPassed, gFailed);
    return gFailed == 0 ? 0 : 1;
}
