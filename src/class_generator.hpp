#pragma once

#include <rsl/utilities>

#include <clang-c/Index.h>

#include "cx_string_view.hpp"

namespace rrg
{
    rsl::result<void> generate_class_static_data(rsl::dynamic_string& contentBuffer, CXCursor cursor, rsl::array_view<const cx_string_view> scopes);
    rsl::result<void> generate_class_runtime_data(rsl::dynamic_string& contentBuffer, CXCursor cursor);
}
