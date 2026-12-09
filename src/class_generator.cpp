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

        void generate_attribute_data(CXCursor cursor, rsl::dynamic_string& contentBuffer, rsl::dynamic_string& staticDataStorageBuffer)
        {
            struct attribute_data_context {
                rsl::dynamic_string& staticDataStorageBuffer;
                const cx_string_view parentSpelling;
                rsl::dynamic_string attributeArrayBuffer{};
                rsl::size_type attributeIndex = 0ull;
            } attributeDataContext{
                .staticDataStorageBuffer = staticDataStorageBuffer,
                .parentSpelling = cx_string_view(clang_getCursorSpelling(cursor)),
            };

            rsl::format_to(
                    attributeDataContext.attributeArrayBuffer,
                    "constexpr static rrfl::attribute_data {}_attributes[] = {{",
                    attributeDataContext.parentSpelling.value());

            rsl::format_to(contentBuffer, "{}_attributes", attributeDataContext.parentSpelling.value());

            clang_visitChildren(
                    cursor,
                    [](CXCursor cursor, CXCursor, CXClientData ctx)
                    {
                        if (clang_isAttribute(clang_getCursorKind(cursor)))
                        {
                            attribute_data_context* context = static_cast<attribute_data_context*>(ctx);
                            const cx_string_view attribute(clang_getCursorSpelling(cursor));
                            if (!attribute.value().is_empty() && attribute.value() != "rsl_reflect_attr"_sv)
                            {
                                rsl::string_view attributeType = attribute.value();
                                rsl::string_view attributePostFix = "{}"_sv;
                                if (attributeType.back() == ')')
                                {
                                    attributeType = attributeType.subview(0, rsl::reverse_linear_search(attributeType, '('));
                                    attributePostFix = ""_sv;
                                }

                                rsl::dynamic_string staticStorageName;
                                rsl::format_to(
                                        staticStorageName, "{}_attrib{}", context->parentSpelling.value(), context->attributeIndex);

                                rsl::format_to(
                                        context->staticDataStorageBuffer,
                                        "constexpr static {} {}={}{};",
                                        attributeType,
                                        staticStorageName,
                                        attribute.value(),
                                        attributePostFix);

                                rsl::format_to(
                                        context->attributeArrayBuffer,
                                        "rrfl::attribute_data{{.type_id=\"{}\"_id128,.data=&{}}},",
                                        rsl::hash_content(attributeType).value,
                                        staticStorageName);

                                ++context->attributeIndex;
                            }
                        }
                        return CXChildVisit_Continue;
                    },
                    &attributeDataContext);

            staticDataStorageBuffer.append(attributeDataContext.attributeArrayBuffer);
            staticDataStorageBuffer.append("};"_sv);
        }

        void generate_data_members(CXCursor cursor, rsl::dynamic_string& contentBuffer, rsl::dynamic_string& staticDataStorageBuffer)
        {
            struct data_members_context
            {
                rsl::dynamic_string& contentBuffer;
                rsl::dynamic_string& staticDataStorageBuffer;
            } attributeDataContext{
                .contentBuffer = contentBuffer,
                .staticDataStorageBuffer = staticDataStorageBuffer,
            };

            clang_visitChildren(
                    cursor,
                    [](CXCursor cursor, CXCursor, CXClientData ctx)
                    {
                        if (clang_getCursorKind(cursor) == CXCursor_FieldDecl)
                        {
                            data_members_context* context = static_cast<data_members_context*>(ctx);
                            context->contentBuffer.append("{.name=\""_sv);
                            context->contentBuffer.append(cx_string_view(clang_getCursorSpelling(cursor)).value());
                            context->contentBuffer.append("\"_sv,.attributes={"_sv);
                            generate_attribute_data(cursor, context->contentBuffer, context->staticDataStorageBuffer);
                            context->contentBuffer.append("},"_sv);

                            const CX_CXXAccessSpecifier accessSpecifier = clang_getCXXAccessSpecifier(cursor);
                            if (accessSpecifier != CX_CXXAccessSpecifier::CX_CXXInvalidAccessSpecifier)
                            {
                                context->contentBuffer.append(".access_spec=rrfl::access_spec_type::"_sv);
                                context->contentBuffer.append(get_access_specifier_spelling(accessSpecifier));
                                context->contentBuffer.append("_access,"_sv);
                            }

                            context->contentBuffer.append("},"_sv);
                        }
                        return CXChildVisit_Continue;
                    },
                    &attributeDataContext);
        }

        //CXChildVisitResult generate_function_members(CXCursor cursor, rsl::pointer<class_context> context)
        //{
        //    if (clang_getCursorKind(cursor) == CXCursor_FieldDecl)
        //    {
        //        rsl::result<void> result = generate_function(context->contentBuffer, cursor); 
        //        if (result.has_errors())
        //        {
        //            context->result = result.propagate();
        //            return CXChildVisit_Break;
        //        }
        //    }
        //    return CXChildVisit_Continue;
        //}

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
        contentBuffer.append(">{private:"_sv);

        rsl::dynamic_string classContentBuffer;
        classContentBuffer.append("public:constexpr static constexpr_string name=\""_sv);
        classContentBuffer.append(cx_string_view(clang_getCursorSpelling(cursor)).value());
        classContentBuffer.append("\";constexpr static constexpr_string full_name=\""_sv);
        classContentBuffer.append(fullName);
        classContentBuffer.append("\";"_sv);

        rsl::format_to(classContentBuffer, "constexpr static id_type name_hash=0x{:X}ull;", rsl::hash_string(fullName));
        rsl::format_to(classContentBuffer, "constexpr static uint64 version={}ull;", version);

        rsl::format_to(classContentBuffer, "constexpr static id128 type_id=\"{}\"_id128;", typeId);

        rsl::format_to(classContentBuffer, "constexpr static id128 type_signature=\"{}\"_id128;", signatureHash);

        classContentBuffer.append("constexpr static array_view attributes=array_view<const rrfl::attribute_data>::from_array("_sv);
        generate_attribute_data(cursor, classContentBuffer, contentBuffer);
        classContentBuffer.append(");constexpr static rrfl::data_member fields[]={"_sv);
        generate_data_members(cursor, classContentBuffer, contentBuffer);
        classContentBuffer.append("};"_sv);

        contentBuffer.append(classContentBuffer);        
        contentBuffer.append("};"_sv);

        return rsl::okay;
    }
} // namespace rrg
