#include "reflection_generator.hpp"

#include <rsl/logging>

#include "class_generator.hpp"
#include "cx_string_view.hpp"
#include "field_generator.hpp"
#include "function_generator.hpp"
#include "utilities.hpp"

namespace rrg
{
    using namespace rsl::literals;

    namespace
    {
        bool has_reflect_attribute(CXCursor cursor)
        {
            bool result = false;
            clang_visitChildren(
                    cursor,
                    [](CXCursor cursor, CXCursor, CXClientData ctx)
                    {
                        if (clang_isAttribute(clang_getCursorKind(cursor)))
                        {
                            if (cx_string_view(clang_getCursorSpelling(cursor)).value() == "rsl_reflect_attr"_sv)
                            {
                                (*static_cast<bool*>(ctx)) = true;
                                return CXChildVisit_Break;
                            }
                            return CXChildVisit_Continue;
                        }

                        return CXChildVisit_Break;
                    },
                    &result);

            return result;
        }

        namespace static_data
        {
            struct generator_context
            {
                rsl::dynamic_string& contentBuffer;
                rsl::result<void> result{};
                rsl::dynamic_array<cx_string_view>& scopes;
                signature_hash_cache signatureHashCache{};
            };

            CXChildVisitResult visit_translation_unit(CXCursor cursor, rsl::pointer<generator_context> context)
            {
                if (!clang_Location_isFromMainFile(clang_getCursorLocation(cursor)))
                {
                    return CXChildVisit_Continue;
                }

                const CXCursorKind kind = clang_getCursorKind(cursor);

                switch (kind)
                {
                    case CXCursor_ClassDecl:
                    case CXCursor_StructDecl:
                    {
                        if (has_reflect_attribute(cursor))
                        {
                            if (rsl::result<void> result = generate_class_static_data(context->contentBuffer, cursor, context->scopes, context->signatureHashCache); result.has_errors())
                            {
                                context->result = result.propagate();
                                return CXChildVisit_Break;
                            }
                        }
                        break;
                    }
                    case CXCursor_FieldDecl:
                    case CXCursor_VarDecl:
                    case CXCursor_FunctionDecl:
                    {
                        break;
                    }
                    case CXCursor_Namespace:
                    {
                        context->scopes.emplace_back(clang_getCursorSpelling(cursor));

                        clang_visitChildren(cursor, [](CXCursor cursor, CXCursor, CXClientData ctx) {
                            return visit_translation_unit(cursor, { static_cast<generator_context*>(ctx) });
                        }, context.ptr);

                        context->scopes.pop_back();

                        if (context->result.has_errors())
                        {
                            return CXChildVisit_Break;
                        }
                        break;
                    }
                    default:
                    {
                        rythe_debugbreak_if_debugger_attached();
                        rlog::error("UNHANDLED: {}", cx_string_view(clang_getCursorSpelling(cursor)).value());
                    }
                }

                return CXChildVisit_Continue;
            }

            rsl::result<void> write_reflection_file_header(
                    rsl::dynamic_string& contentBuffer, const rfs::view& sourceFile)
            {
                const rsl::pointer<const rfs::file_solution> solution = sourceFile.get_solution();
                rsl::pointer<const rfs::local_disk_archive> nativeArchive;
                if (!solution || !(nativeArchive = { dynamic_cast<const rfs::local_disk_archive*>(solution->get_provider().ptr) }))
                {
                    return rsl::make_error(rsl::filesystem_error::invalid_solution, "Source file is not a native file.");
                }

                rsl::format_to(
                        contentBuffer,
                        "#pragma once\n#include<rsl/reflection>\n#include\"{}\"\nnamespace rsl{{",
                        nativeArchive->get_absolute_path(*solution));

                return rsl::okay;
            }
        }

        rsl::result<void> generate_static_data(
                CXTranslationUnit translationUnit,
                const rfs::view& sourceFile,
                rfs::view& outputFile,
                rsl::dynamic_string& contentBuffer)
        {
            contentBuffer.clear();

            CXCursor cursor = clang_getTranslationUnitCursor(translationUnit);

            outputFile.replace_extension(".hpp");
            if (outputFile.exists())
            {
                if (rsl::result<void> result = outputFile.delete_entry(); result.has_errors())
                {
                    rlog::trace("Failed to delete file \"{}\".", outputFile.path());
                    return result.propagate();
                }
            }

            rlog::trace("Creating file \"{}\".", outputFile.path());
            if (rsl::result<void> result = outputFile.create(); result.has_errors())
            {
                return result.propagate();
            }

            if (rsl::result<void> result = static_data::write_reflection_file_header(contentBuffer, sourceFile);
                result.has_errors())
            {
                return result.propagate();
            }

            rsl::dynamic_array<cx_string_view> scopes;
            scopes.reserve(4ull);
            static_data::generator_context context{ .contentBuffer = contentBuffer, .result = {}, .scopes = scopes };
            clang_visitChildren(cursor, [](CXCursor cursor, CXCursor, CXClientData ctx) {
                return static_data::visit_translation_unit(cursor, { static_cast<static_data::generator_context*>(ctx) });
            }, &context);

            if (context.result.has_errors())
            {
                return context.result.propagate();
            }

            contentBuffer += "}"_sv;

            if (rsl::result<void> result = outputFile.write(contentBuffer.view()); result.has_errors())
            {
                return result.propagate();
            }

            return rsl::okay;
        }

        namespace runtime_data
        {
            struct scope
            {
                cx_string_view spelling;
                bool isGenerated;
            };

            struct generator_context
            {
                rsl::dynamic_string& contentBuffer;
                rsl::dynamic_string& staticDataStorageBuffer;
                rsl::result<void> result;
                rsl::dynamic_array<scope>& scopes;
            };

            void generate_scopes(rsl::dynamic_string& contentBuffer, rsl::array_view<scope> scopes)
            {
                if (scopes.is_empty())
                {
                    return;
                }

                for (auto& scope : scopes)
                {
                    if (!scope.isGenerated)
                    {
                        rsl::format_to(contentBuffer, ".add_namespace(\"{}\"_sv)", scope.spelling.value());
                        scope.isGenerated = true;
                    }
                }
            }

            void generate_class(rsl::dynamic_string& contentBuffer, CXCursor cursor)
            {
                contentBuffer.append(".add_type<::"_sv);
                append_reconstructed_type_name(contentBuffer, clang_getCursorType(cursor));
                contentBuffer.append(">(\""_sv);
                contentBuffer.append(cx_string_view(clang_getCursorSpelling(cursor)).value());
                contentBuffer.append("\"_sv)"_sv);
            }

            void generate_field(
                    rsl::dynamic_string& contentBuffer,
                    rsl::dynamic_string& staticDataStorageBuffer,
                    CXCursor cursor,
                    rsl::array_view<scope> scopes)
            {
                contentBuffer.append(".add_field<"_sv);
                append_reconstructed_type_name(contentBuffer, clang_getCursorType(cursor));
                contentBuffer.append(">(\""_sv);
                const cx_string_view fieldName(clang_getCursorSpelling(cursor));
                contentBuffer.append(fieldName.value());
                contentBuffer.append("\"_sv,&::");
                for (auto& scope : scopes)
                {
                    contentBuffer.append(scope.spelling.value());
                    contentBuffer.append("::");
                }
                contentBuffer.append(fieldName.value());
                contentBuffer.append(',');
                generate_attribute_static_data(cursor, contentBuffer, staticDataStorageBuffer);

                const CX_CXXAccessSpecifier accessSpecifier = clang_getCXXAccessSpecifier(cursor);
                if (accessSpecifier != CX_CXXAccessSpecifier::CX_CXXInvalidAccessSpecifier)
                {
                    contentBuffer.append(",rrfl::access_spec_type::"_sv);
                    contentBuffer.append(get_access_specifier_spelling(accessSpecifier));
                    contentBuffer.append("_access"_sv);
                }

                contentBuffer.append(')');
            }

            void generate_function(
                    rsl::dynamic_string& contentBuffer,
                    rsl::dynamic_string& staticDataStorageBuffer,
                    CXCursor cursor,
                    rsl::array_view<scope> scopes)
            {
                contentBuffer.append(".add_function<"_sv);
                append_reconstructed_type_name(contentBuffer, clang_getCursorType(cursor));
                contentBuffer.append(">(\""_sv);
                const cx_string_view functionName(clang_getCursorSpelling(cursor));
                contentBuffer.append(functionName.value());
                contentBuffer.append("\"_sv,&::");
                for (auto& scope : scopes)
                {
                    contentBuffer.append(scope.spelling.value());
                    contentBuffer.append("::");
                }
                contentBuffer.append(functionName.value());
                contentBuffer.append(',');
                generate_attribute_static_data(cursor, contentBuffer, staticDataStorageBuffer);

                const CX_CXXAccessSpecifier accessSpecifier = clang_getCXXAccessSpecifier(cursor);
                if (accessSpecifier != CX_CXXAccessSpecifier::CX_CXXInvalidAccessSpecifier)
                {
                    contentBuffer.append(",rrfl::access_spec_type::"_sv);
                    contentBuffer.append(get_access_specifier_spelling(accessSpecifier));
                    contentBuffer.append("_access"_sv);
                }

                contentBuffer.append(')');
            }

            CXChildVisitResult visit_translation_unit(CXCursor cursor, rsl::pointer<generator_context> context)
            {
                if (!clang_Location_isFromMainFile(clang_getCursorLocation(cursor)))
                {
                    return CXChildVisit_Continue;
                }

                const CXCursorKind kind = clang_getCursorKind(cursor);

                switch (kind)
                {
                    case CXCursor_ClassDecl:
                    case CXCursor_StructDecl:
                    {
                        if (has_reflect_attribute(cursor))
                        {
                            generate_scopes(context->contentBuffer, context->scopes);
                            generate_class(context->contentBuffer, cursor);
                        }
                        break;
                    }
                    case CXCursor_FieldDecl:
                    case CXCursor_VarDecl:
                    {
                        if (has_reflect_attribute(cursor))
                        {
                            generate_scopes(context->contentBuffer, context->scopes);
                            generate_field(context->contentBuffer, context->staticDataStorageBuffer, cursor, context->scopes);
                        }
                        break;
                    }
                    case CXCursor_FunctionDecl:
                    {
                        if (has_reflect_attribute(cursor))
                        {
                            generate_scopes(context->contentBuffer, context->scopes);
                            generate_function(context->contentBuffer, context->staticDataStorageBuffer, cursor, context->scopes);
                        }
                        break;
                    }
                    case CXCursor_Namespace:
                    {
                        context->scopes.push_back(
                                { .spelling = cx_string_view(clang_getCursorSpelling(cursor)), .isGenerated = false });

                        clang_visitChildren(cursor, [](CXCursor cursor, CXCursor, CXClientData ctx) {
                            return visit_translation_unit(cursor, { static_cast<generator_context*>(ctx) });
                        }, context.ptr);

                        context->scopes.pop_back();

                        if (context->result.has_errors())
                        {
                            return CXChildVisit_Break;
                        }
                        break;
                    }
                    default:
                    {
                        rythe_debugbreak_if_debugger_attached();
                        rlog::error(
                                "UNHANDLED: \"{}\" - \"{}\" - \"{}\"",
                                cx_string_view(clang_getCursorKindSpelling(cursor.kind)).value(),
                                cx_string_view(clang_getTypeSpelling(clang_getCursorType(cursor))).value(),
                                cx_string_view(clang_getCursorSpelling(cursor)).value());
                    }
                }

                return CXChildVisit_Continue;
            }

            void write_reflection_file_header(rsl::dynamic_string& contentBuffer, const rfs::view& outputFile)
            {
                rsl::format_to(
                        contentBuffer,
                        "#include<rsl/reflection>\n#include\"{}\"\nnamespace rythe::reflection{{void "
                        "report_reflection_data(rrfl::reflection_registry&registry){{using namespace rsl::literals;using namespace rsl;",
                        outputFile.filename());
            }
        } // namespace runtime_data

        rsl::result<void> generate_runtime_data(
                CXTranslationUnit translationUnit,
                rfs::view& outputFile,
                rsl::dynamic_string& contentBuffer)
        {
            contentBuffer.clear();
            runtime_data::write_reflection_file_header(contentBuffer, outputFile);

            CXCursor cursor = clang_getTranslationUnitCursor(translationUnit);

            outputFile.replace_extension(".cpp");
            if (outputFile.exists())
            {
                if (rsl::result<void> result = outputFile.delete_entry(); result.has_errors())
                {
                    rlog::trace("Failed to delete file \"{}\".", outputFile.path());
                    return result.propagate();
                }
            }

            rlog::trace("Creating file \"{}\".", outputFile.path());
            if (rsl::result<void> result = outputFile.create(); result.has_errors())
            {
                return result.propagate();
            }

            rsl::dynamic_string translationUnitContentBuffer = rsl::dynamic_string::from_view("registry"_sv);
            rsl::dynamic_array<runtime_data::scope> scopes;
            scopes.reserve(4ull);
            runtime_data::generator_context context{ .contentBuffer = translationUnitContentBuffer, .staticDataStorageBuffer = contentBuffer, .result = {}, .scopes = scopes };
            clang_visitChildren(cursor, [](CXCursor cursor, CXCursor, CXClientData ctx) {
                return runtime_data::visit_translation_unit(cursor, { static_cast<runtime_data::generator_context*>(ctx) });
            }, &context);

            if (context.result.has_errors())
            {
                return context.result.propagate();
            }

            contentBuffer.append(translationUnitContentBuffer);
            contentBuffer.append(";}}"_sv);

            if (rsl::result<void> result = outputFile.write(contentBuffer.view()); result.has_errors())
            {
                return result.propagate();
            }

            return rsl::okay;
        }
    } // namespace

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
