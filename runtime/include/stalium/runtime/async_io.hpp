#pragma once

#include "stalium/runtime/runtime.hpp"

namespace stalium::runtime {

extern "C" {
// These lazy tasks return a byte (0–255) or EOF (-1), and 0 for an elapsed timer.
// Invalid input, operation failure and cancellation yield -2.
[[nodiscard]] IntTask *stalium_runtime_v1_async_read_byte(Context *context, const void *path,
                                                          std::int64_t offset) noexcept;
[[nodiscard]] IntTask *stalium_runtime_v1_async_sleep(Context *context,
                                                      std::int64_t milliseconds) noexcept;
}

} // namespace stalium::runtime
