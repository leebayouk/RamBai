#pragma once

#include <string>

namespace rambai {

[[nodiscard]] bool is_startup_task_enabled() noexcept;
[[nodiscard]] bool set_startup_task_enabled(bool enable, std::wstring* error_out = nullptr);

}  // namespace rambai
