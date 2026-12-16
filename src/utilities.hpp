#pragma once

#include <rsl/string>

#include <clang-c/Index.h>

namespace rrg
{
    inline rsl::string_view get_access_specifier_spelling(CX_CXXAccessSpecifier accessSpecifier)
    {
        using namespace rsl::literals;
        switch (accessSpecifier)
        {
            case CX_CXXInvalidAccessSpecifier: return "invalid"_sv;
            case CX_CXXPublic: return "public"_sv;
            case CX_CXXProtected: return "protected"_sv;
            case CX_CXXPrivate: return "private"_sv;
        }
        return "unknown"_sv;
    }

    inline void append_reconstructed_type_name(rsl::dynamic_string& contentBuffer, const CXType& type, bool useVersionedName = false, rsl::uint64* version = nullptr)
    {
        using namespace rsl::literals;

        if (type.kind >= CXTypeKind::CXType_Pointer && type.kind <= CXTypeKind::CXType_RValueReference)
        {
            std::underlying_type_t<CXTypeKind> idx = type.kind - CXTypeKind::CXType_Pointer;

            const static rsl::string_view decoration[] = { "*", "OBJECTIVE C IS NOT SUPPORTED", "&", "&&" };
            append_reconstructed_type_name(contentBuffer, clang_getPointeeType(type), useVersionedName);
            contentBuffer.append(decoration[idx]);
            if (clang_isConstQualifiedType(type))
            {
                contentBuffer.append("const"_sv);
            }
            return;
        }

        CXCursor declarationCursor = clang_getTypeDeclaration(type);

        const rsl::size_type contentBufferOffset = contentBuffer.size();
        if (useVersionedName)
        {
            struct attribute_search_context {
                rsl::dynamic_string& contentBuffer;
                rsl::uint64* version;
            } ctx{ .contentBuffer = contentBuffer, .version = version };

            clang_visitChildren(
                    declarationCursor,
                    [](CXCursor cursor, CXCursor, CXClientData ctx)
                    {
                        if (clang_isAttribute(clang_getCursorKind(cursor)))
                        {
                            const cx_string_view attribute(clang_getCursorSpelling(cursor));
                            if (rsl::size_type offset = rsl::linear_search_sequence(attribute.value(), "versioned_type("_sv);
                                offset != rsl::npos)
                            {
                                attribute_search_context* context = static_cast<attribute_search_context*>(ctx);

                                rsl::string_view nameOverride = attribute.value().subview(offset + 16ull);
                                nameOverride = nameOverride.subview(rsl::linear_search_not_eq(nameOverride, rsl::white_space{}));
                                nameOverride = nameOverride.subview(rsl::linear_search_outside_collection(nameOverride, "\":"_sv));

                                const rsl::size_type nameEnd = rsl::linear_search(nameOverride, '\"');

                                if (context->version)
                                {
                                    rsl::string_view versionString = nameOverride.subview(nameEnd);
                                    versionString = versionString.subview(rsl::linear_search_collection(versionString, "0123456789"_sv));
                                    versionString = versionString.subview(
                                            0ull, rsl::reverse_linear_search_collection(versionString, "0123456789"_sv) + 1ull);

                                    rsl::result<rsl::uint64> parseResult = rsl::parse_uint64(versionString);
                                    if (parseResult.has_errors())
                                    {
                                        rsl::scoped_assert_on_error noAssert(false);
                                        parseResult.report_errors_and_resolve();
                                    }

                                    *context->version = parseResult.value_or(static_cast<rsl::uint64>(-1ll));
                                }

                                nameOverride = nameOverride.subview(0ull, nameEnd);

                                context->contentBuffer.append(nameOverride);
                                return CXChildVisit_Break;
                            }
                            return CXChildVisit_Continue;
                        }

                        return CXChildVisit_Break;
                    },
                    &ctx);
        }

        if (contentBuffer.size() == contentBufferOffset)
        {
            cx_string_view displayName(clang_getTypeSpelling(clang_getCursorType(declarationCursor)));
            // Primitive types (e.g. bool) return no declaration here, so just use the display name
            if (displayName.value().is_empty())
            {
                displayName = cx_string_view(clang_getTypeSpelling(clang_getUnqualifiedType(type)));
            }
            contentBuffer.append(displayName.value());
        }

        if (clang_isConstQualifiedType(type))
        {
            contentBuffer.append(" const"_sv);
        }
    }

    inline bool has_reflect_attribute(CXCursor cursor)
    {
        using namespace rsl::literals;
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
} // namespace rrg
