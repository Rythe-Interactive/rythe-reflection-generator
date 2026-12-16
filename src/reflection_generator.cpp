#include "reflection_generator.hpp"

#include <rsl/logging>

#include "cx_string_view.hpp"
#include "utilities.hpp"

#include "static_data_generator.hpp"
#include "runtime_data_generator.hpp"

namespace rrg
{
    using namespace rsl::literals;

    rsl::result<void> process_translation_unit(
            CXTranslationUnit translationUnit, const rfs::view& sourceFile, rfs::view& outputFile, rsl::dynamic_string& contentBuffer)
    {
        if (rsl::result<void> result = generate_static_data(translationUnit, sourceFile, outputFile, contentBuffer);
            result.has_errors())
        {
            return result.propagate();
        }

        if (rsl::result<void> result = generate_runtime_data(translationUnit, outputFile, contentBuffer);
            result.has_errors())
        {
            return result.propagate();
        }

        return rsl::okay;
    }
} // namespace rrg
