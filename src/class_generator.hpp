#pragma once

#include <rsl/utilities>

#include <clang-c/Index.h>

#include "cx_string_view.hpp"

namespace rrg
{
    struct type_id {
        rsl::id128 typeId;
        rsl::uint64 version;
    };

    constexpr bool operator==(const type_id& lhs, const type_id& rhs) noexcept
    {
        return lhs.typeId == rhs.typeId && lhs.version == rhs.version;
    }

    using signature_hash_cache = rsl::dynamic_map<type_id, rsl::id128>;

    rsl::result<void> generate_class_static_data(
            rsl::dynamic_string& contentBuffer,
            CXCursor cursor, rsl::array_view<const cx_string_view> scopes, signature_hash_cache& signatureHashCache);
}
