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
        struct type_id_info
        {
            rsl::id128 typeId;
            rsl::uint64 version = 0ull;
            rsl::dynamic_string fullName;
        };

        rsl::result<type_id_info> get_type_id_info(CXCursor cursor)
        {
            type_id_info result{};
            append_reconstructed_type_name(result.fullName, clang_getCursorType(cursor), true, &result.version);
            if (result.version == static_cast<rsl::uint64>(-1ll))
            {
                return rsl::make_error(rsl::parse_error::invalid_string);
            }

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
                                *static_cast<rsl::id128*>(ctx) = rsl::parse_id128(attribute.value().subview(offset, rsl::reverse_linear_search_not_eq(attribute.value(), ')') - offset));
                                return CXChildVisit_Break;
                            }
                            return CXChildVisit_Continue;
                        }

                        return CXChildVisit_Break;
                    },
                    &result.typeId);

            if (result.typeId == rsl::zero_id_128)
            {
                result.typeId = rsl::hash_content(result.fullName.view()).value;
            }

            return result;
        }

        struct class_context
        {
            rsl::dynamic_string& contentBuffer;
            rsl::result<void> result;
        };

        [[maybe_unused]] CXChildVisitResult visit_members(CXCursor cursor, rsl::pointer<class_context> context)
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

        rsl::result<rsl::id128> calculate_signature_hash(CXCursor cursor, signature_hash_cache& signatureHashCache)
        {
            struct signature_hash_context {
                rsl::hash_state hashState;
                signature_hash_cache& signatureHashCache;
                rsl::result<void> result{};
            } signatureHashContext{ .hashState{}, .signatureHashCache = signatureHashCache };

            clang_visitChildren(
                    cursor,
                    [](CXCursor cursor, CXCursor, CXClientData ctx)
                    {
                        signature_hash_context* context = static_cast<signature_hash_context*>(ctx);

                        CXCursorKind kind = clang_getCursorKind(cursor);
                        if (clang_isAttribute(kind))
                        {
                            const cx_string_view attribute(clang_getCursorSpelling(cursor));
                            if (!attribute.value().is_empty() && attribute.value() != "rsl_reflect_attr"_sv)
                            {
                                rsl::append_content_hash(context->hashState, attribute.value());
                            }
                            return CXChildVisit_Continue;
                        }

                        switch (kind)
                        {
                            case CXCursor_FieldDecl:
                            {
                                const CXType fieldType = clang_getCursorType(cursor);
                                const CXType unqualifiedType = clang_getUnqualifiedType(fieldType);

                                if (unqualifiedType.kind >= CXType_FirstBuiltin && unqualifiedType.kind <= CXType_LastBuiltin)
                                {
                                    rsl::append_content_hash(context->hashState, cx_string_view(clang_getTypeSpelling(fieldType)).value());
                                }
                                else
                                {
                                    rsl::result<type_id_info> typeIdInfoResult = get_type_id_info(cursor);
                                    if (typeIdInfoResult.has_errors())
                                    {
                                        context->result = typeIdInfoResult.propagate();
                                        return CXChildVisit_Break;
                                    }

                                    auto& [typeId, version, fullName] = typeIdInfoResult.value();

                                    rsl::id128 signatureHash;
                                    if (const rsl::id128* cachedHash =
                                                context->signatureHashCache.find({ .typeId = typeId, .version = version });
                                        cachedHash != nullptr)
                                    {
                                        signatureHash = *cachedHash;
                                    }
                                    else
                                    {
                                        rsl::result<rsl::id128> signatureResult =
                                                calculate_signature_hash(cursor, context->signatureHashCache);
                                        if (signatureResult.has_errors())
                                        {
                                            context->result = signatureResult.propagate();
                                            return CXChildVisit_Break;
                                        }
                                        signatureHash = signatureResult.value();

                                        context->signatureHashCache.emplace({ .typeId = typeId, .version = version }, signatureHash);
                                    }

                                    rsl::append_content_hash(context->hashState, rsl::get_byte_view(signatureHash));
                                }

                                clang_visitChildren(
                                        cursor,
                                        [](CXCursor cursor, CXCursor, CXClientData ctx)
                                        {
                                            if (clang_isAttribute(clang_getCursorKind(cursor)))
                                            {
                                                const cx_string_view attribute(clang_getCursorSpelling(cursor));
                                                if (!attribute.value().is_empty() && attribute.value() != "rsl_reflect_attr"_sv)
                                                {
                                                    rsl::append_content_hash(*static_cast<rsl::hash_state*>(ctx), attribute.value());
                                                }
                                            }
                                            return CXChildVisit_Continue;
                                        },
                                        &context->hashState);
                                break;
                            }
                            default: break;
                        }

                        return CXChildVisit_Continue;
                    },
                    &signatureHashContext);

            if (signatureHashContext.result.has_errors())
            {
                return signatureHashContext.result.propagate();
            }

            return rsl::end_content_hash(signatureHashContext.hashState).value;
        }
    } // namespace

    rsl::result<void> generate_class_static_data(
            rsl::dynamic_string& contentBuffer,
            CXCursor cursor,
            rsl::array_view<const cx_string_view> scopes,
            signature_hash_cache& signatureHashCache)
    {
        struct nested_struct_context {
            rsl::dynamic_string& contentBuffer;
            rsl::array_view<const cx_string_view> scopes;
            signature_hash_cache& signatureHashCache;
            rsl::result<void> result{};
        } nestedStructContext{ .contentBuffer = contentBuffer, .scopes = scopes, .signatureHashCache = signatureHashCache };
        clang_visitChildren(
                cursor,
                [](CXCursor cursor, CXCursor, CXClientData ctx)
                {
                    CXCursorKind kind = clang_getCursorKind(cursor);
                    if (kind == CXCursor_ClassDecl || kind == CXCursor_StructDecl)
                    {
                        nested_struct_context* nestedStructContext = static_cast<nested_struct_context*>(ctx);

                        if (rsl::result<void> result = generate_class_static_data(
                                    nestedStructContext->contentBuffer,
                                    cursor,
                                    nestedStructContext->scopes,
                                    nestedStructContext->signatureHashCache);
                            result.has_errors())
                        {
                            nestedStructContext->result = result.propagate();
                            return CXChildVisit_Break;
                        }
                    }

                    return CXChildVisit_Continue;
                },
                &nestedStructContext);

        if (nestedStructContext.result.has_errors())
        {
            return nestedStructContext.result.propagate();
        }

        contentBuffer.append("template<>struct type_info<::"_sv);
        append_reconstructed_type_name(contentBuffer, clang_getCursorType(cursor), false);

        rsl::result<type_id_info> typeIdInfoResult = get_type_id_info(cursor);
        if (typeIdInfoResult.has_errors())
        {
            return typeIdInfoResult.propagate();
        }

        auto& [typeId, version, fullName] = typeIdInfoResult.value();

        rsl::id128 signatureHash;
        if (const rsl::id128* cachedHash = signatureHashCache.find({ .typeId = typeId, .version = version }); cachedHash != nullptr)
        {
            signatureHash = *cachedHash;
        }
        else
        {
            rsl::result<rsl::id128> signatureResult = calculate_signature_hash(cursor, signatureHashCache);
            if (signatureResult.has_errors())
            {
                return signatureResult.propagate();
            }
            signatureHash = signatureResult.value();
            signatureHashCache.emplace({ .typeId = typeId, .version = version }, signatureHash);
        }

        contentBuffer.append(">{constexpr static constexpr_string name=\""_sv);
        contentBuffer.append(cx_string_view(clang_getCursorSpelling(cursor)).value());
        contentBuffer.append("\";constexpr static constexpr_string full_name=\""_sv);
        contentBuffer.append(fullName);
        contentBuffer.append("\";constexpr static id_type name_hash=0x"_sv);
        rsl::format_to(contentBuffer, "{:X}", rsl::hash_string(fullName));
        contentBuffer.append("ull;constexpr static uint64 version="_sv);
        rsl::format_to(contentBuffer, "{}", version);
        contentBuffer.append("ull;constexpr static id128 type_id="_sv);
        rsl::format_to(
                contentBuffer,
                "\"{:02X}{:02X}{:02X}{:02X}-{:02X}{:02X}-{:02X}{:02X}-{:02X}{:02X}-{:02X}{:02X}{:02X}{:02X}{:02X}{:02X}\"_id128;",
                typeId.data8[0],
                typeId.data8[1],
                typeId.data8[2],
                typeId.data8[3],
                typeId.data8[4],
                typeId.data8[5],
                typeId.data8[6],
                typeId.data8[7],
                typeId.data8[8],
                typeId.data8[9],
                typeId.data8[10],
                typeId.data8[11],
                typeId.data8[12],
                typeId.data8[13],
                typeId.data8[14],
                typeId.data8[15]);

        contentBuffer.append("constexpr static id128 type_signature="_sv);
        rsl::format_to(
                contentBuffer,
                "\"{:02X}{:02X}{:02X}{:02X}-{:02X}{:02X}-{:02X}{:02X}-{:02X}{:02X}-{:02X}{:02X}{:02X}{:02X}{:02X}{:02X}\"_id128;",
                signatureHash.data8[0],
                signatureHash.data8[1],
                signatureHash.data8[2],
                signatureHash.data8[3],
                signatureHash.data8[4],
                signatureHash.data8[5],
                signatureHash.data8[6],
                signatureHash.data8[7],
                signatureHash.data8[8],
                signatureHash.data8[9],
                signatureHash.data8[10],
                signatureHash.data8[11],
                signatureHash.data8[12],
                signatureHash.data8[13],
                signatureHash.data8[14],
                signatureHash.data8[15]);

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
