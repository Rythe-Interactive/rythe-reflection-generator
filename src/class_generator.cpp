#include "class_generator.hpp"

#include <rsl/containers>

#include "field_generator.hpp"
#include "function_generator.hpp"
#include "utilities.hpp"

namespace rrg
{
    using namespace rsl::literals;

    namespace
    {
        bool handle_id_override_attribute(CXCursor cursor, rsl::dynamic_string& contentBuffer)
        {
            const rsl::size_type contentBufferOffset = contentBuffer.size();
            clang_visitChildren(
                    cursor,
                    [](CXCursor cursor, CXCursor, CXClientData ctx)
                    {
                        if (clang_isAttribute(clang_getCursorKind(cursor)))
                        {
                            const cx_string_view attribute(clang_getCursorSpelling(cursor));
                            if (rsl::size_type offset = rsl::linear_search_sequence(attribute.value(), "override_type_id("_sv);
                                offset != rsl::npos)
                            {
                                offset += 18ull;
                                static_cast<rsl::dynamic_string*>(ctx)->append(
                                        attribute.value().subview(offset, rsl::reverse_linear_search_not_eq(attribute.value(), ')') - offset));
                                return CXChildVisit_Break;
                            }
                            return CXChildVisit_Continue;
                        }

                        return CXChildVisit_Break;
                    },
                    &contentBuffer);

            return contentBuffer.size() != contentBufferOffset;
        }

        struct class_context
        {
            rsl::dynamic_string& contentBuffer;
            rsl::result<void> result;
        };

        CXChildVisitResult visit_members(CXCursor cursor, rsl::pointer<class_context> context)
        {
            CXCursorKind kind = clang_getCursorKind(cursor);

            if (clang_isAttribute(kind))
            {
                const cx_string_view attribute(clang_getCursorSpelling(cursor));
                if (!attribute.value().is_empty() && attribute.value() != "rsl_reflect_attr"_sv)
                {
                    context->contentBuffer.append(".add_attribute("_sv);
                    context->contentBuffer.append(attribute.value());
                    if (attribute.value().back() != ')')
                    {
                        context->contentBuffer.append("()"_sv);
                    }
                    context->contentBuffer.append(')');
                }
                return CXChildVisit_Continue;
            }

            switch (kind)
            {
                case CXCursor_ClassDecl:
                case CXCursor_StructDecl:
                {
                    //if (rsl::result<void> result = generate_class_runtime_data(context->contentBuffer, cursor); result.has_errors())
                    //{
                    //    context->result = result.propagate();
                    //    return CXChildVisit_Break;
                    //}
                    break;
                }
                case CXCursor_FieldDecl:
                {
                    if (rsl::result<void> result = generate_field(context->contentBuffer, cursor); result.has_errors())
                    {
                        context->result = result.propagate();
                        return CXChildVisit_Break;
                    }
                    break;
                }
                case CXCursor_CXXMethod:
                {
                    if (rsl::result<void> result = generate_function(context->contentBuffer, cursor); result.has_errors())
                    {
                        context->result = result.propagate();
                        return CXChildVisit_Break;
                    }
                    break;
                }
                default: break;
            }

            return CXChildVisit_Continue;
        }
    } // namespace

    rsl::result<void> generate_class_static_data(
            [[maybe_unused]] rsl::dynamic_string& contentBuffer,
            [[maybe_unused]] CXCursor cursor,
            [[maybe_unused]] rsl::array_view<const cx_string_view> scopes)
    {
        contentBuffer.append("struct type_info<::"_sv);
        append_reconstructed_type_name(contentBuffer, clang_getCursorType(cursor), false);

        rsl::dynamic_string fullName;
        rsl::uint64 version = 0ull;
        append_reconstructed_type_name(fullName, clang_getCursorType(cursor), true, &version);
        if (version == static_cast<rsl::uint64>(-1ll))
        {
            return rsl::make_error(rsl::parse_error::invalid_string);
        }

        contentBuffer.append(">{constexpr static constexpr_string name=\""_sv);
        contentBuffer.append(cx_string_view(clang_getCursorSpelling(cursor)).value());
        contentBuffer.append("\";constexpr static constexpr_string full_name=\""_sv);
        contentBuffer.append(fullName);
        contentBuffer.append("\";constexpr static id_type name_hash=0x"_sv);
        rsl::format_to(contentBuffer, "{:X}", rsl::hash_string(fullName));
        contentBuffer.append("ull;constexpr static uint64 version="_sv);
        rsl::format_to(contentBuffer, "{}", version);
        contentBuffer.append("ull;constexpr static id128 type_id=\""_sv);
        if (!handle_id_override_attribute(cursor, contentBuffer))
        {
            const rsl::content_hash fullNameHash128 = rsl::hash_content(fullName.view());
            rsl::format_to(
                    contentBuffer,
                    "{:X}{:X}{:X}{:X}-{:X}{:X}-{:X}{:X}-{:X}{:X}-{:X}{:X}{:X}{:X}{:X}{:X}",
                    fullNameHash128.value.data8[0],
                    fullNameHash128.value.data8[1],
                    fullNameHash128.value.data8[2],
                    fullNameHash128.value.data8[3],
                    fullNameHash128.value.data8[4],
                    fullNameHash128.value.data8[5],
                    fullNameHash128.value.data8[6],
                    fullNameHash128.value.data8[7],
                    fullNameHash128.value.data8[8],
                    fullNameHash128.value.data8[9],
                    fullNameHash128.value.data8[10],
                    fullNameHash128.value.data8[11],
                    fullNameHash128.value.data8[12],
                    fullNameHash128.value.data8[13],
                    fullNameHash128.value.data8[14],
                    fullNameHash128.value.data8[15]);
        }
        contentBuffer.append("\"_id128;constexpr static id128 type_signature=\""_sv);
        contentBuffer.append("FFFFFFFF-FFFF-FFFF-FFFF-FFFFFFFFFFFF"_sv);
        contentBuffer.append("\"_id128;"_sv);
        contentBuffer.append("};"_sv);
        return rsl::okay;
    }

    //rsl::result<void> generate_class_runtime_data(rsl::dynamic_string& contentBuffer, CXCursor cursor)
    //{
    //    contentBuffer.append(".add_type(\""_sv);
    //    contentBuffer.append(cx_string_view(clang_getCursorSpelling(cursor)).value());
    //    contentBuffer.append("\"_sv,rrfl::type_builder{}"_sv);

    //    class_context context{ .contentBuffer = contentBuffer, .result = {} };
    //    clang_visitChildren(cursor, [](CXCursor cursor, CXCursor, CXClientData ctx) {
    //        return visit_members(cursor, { static_cast<class_context*>(ctx) });
    //    }, &context);

    //    if (context.result.has_errors())
    //    {
    //        return context.result.propagate();
    //    }

    //    contentBuffer.append(')');

    //    return rsl::okay;
    //}
} // namespace rrg
