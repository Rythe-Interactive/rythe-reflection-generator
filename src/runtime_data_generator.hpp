#pragma once
#include <rsl/filesystem>
#include <rsl/utilities>

#include <clang-c/Index.h>

namespace rrg
{
    rsl::result<void> generate_runtime_data(CXTranslationUnit translationUnit, rfs::view& outputFile, rsl::dynamic_string& contentBuffer);
}
