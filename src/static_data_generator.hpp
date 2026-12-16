#pragma once

#include <rsl/filesystem>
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

    void generate_attribute_static_data(CXCursor cursor, rsl::dynamic_string& contentBuffer, rsl::dynamic_string& staticDataStorageBuffer);

    using signature_hash_cache = rsl::dynamic_map<type_id, rsl::id128>;

    rsl::result<void> generate_class_static_data(
            rsl::dynamic_string& contentBuffer,
            CXCursor cursor, rsl::array_view<const cx_string_view> scopes, signature_hash_cache& signatureHashCache);

    rsl::result<void> generate_static_data(CXTranslationUnit translationUnit, const rfs::view& sourceFile, rfs::view& outputFile, rsl::dynamic_string& contentBuffer);
}
