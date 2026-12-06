#pragma once

#include <windows.h>

namespace rambai::gdi {

template <typename HandleT>
class UniqueGdi {
public:
    UniqueGdi() noexcept = default;
    explicit UniqueGdi(HandleT h) noexcept : handle_(h) {}
    ~UniqueGdi() noexcept { reset(); }

    UniqueGdi(const UniqueGdi&) = delete;
    UniqueGdi& operator=(const UniqueGdi&) = delete;

    UniqueGdi(UniqueGdi&& other) noexcept : handle_(other.handle_) { other.handle_ = nullptr; }
    UniqueGdi& operator=(UniqueGdi&& other) noexcept {
        if (this != &other) {
            reset();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    void reset(HandleT h = nullptr) noexcept {
        if (handle_) {
            DeleteObject(handle_);
        }
        handle_ = h;
    }

    [[nodiscard]] HandleT get() const noexcept { return handle_; }
    explicit operator bool() const noexcept { return handle_ != nullptr; }

private:
    HandleT handle_ = nullptr;
};

using UniqueFont = UniqueGdi<HFONT>;
using UniqueBrush = UniqueGdi<HBRUSH>;
using UniquePen = UniqueGdi<HPEN>;
using UniqueBitmap = UniqueGdi<HBITMAP>;

class UniqueIcon {
public:
    UniqueIcon() noexcept = default;
    explicit UniqueIcon(HICON h) noexcept : handle_(h) {}
    ~UniqueIcon() noexcept { reset(); }

    UniqueIcon(const UniqueIcon&) = delete;
    UniqueIcon& operator=(const UniqueIcon&) = delete;

    void reset(HICON h = nullptr) noexcept {
        if (handle_) {
            DestroyIcon(handle_);
        }
        handle_ = h;
    }

    [[nodiscard]] HICON get() const noexcept { return handle_; }

private:
    HICON handle_ = nullptr;
};

class MemDC {
public:
    explicit MemDC(HDC ref_dc) noexcept : dc_(CreateCompatibleDC(ref_dc)) {}
    ~MemDC() noexcept {
        if (dc_) {
            DeleteDC(dc_);
        }
    }

    MemDC(const MemDC&) = delete;
    MemDC& operator=(const MemDC&) = delete;

    [[nodiscard]] HDC get() const noexcept { return dc_; }
    explicit operator bool() const noexcept { return dc_ != nullptr; }

private:
    HDC dc_ = nullptr;
};

}  // namespace rambai::gdi
