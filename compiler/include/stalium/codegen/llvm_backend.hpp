#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace stalium::codegen {

// Consumes the same textual IR as the external backend. The driver retains linking.
[[nodiscard]] bool emit_native_object(std::string_view ir, const std::filesystem::path &output,
                                      std::string &error);

} // namespace stalium::codegen
