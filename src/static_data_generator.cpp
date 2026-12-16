#include "static_data_generator.hpp"
#include <rsl/containers>
#include <rsl/logging>

#include "utilities.hpp"

namespace rrg
{
    using namespace rsl::literals;

    void generate_attribute_static_data(CXCursor cursor, rsl::dynamic_string& contentBuffer, rsl::dynamic_string& staticDataStorageBuffer)
    {
        struct attribute_data_context
        {
            rsl::dynamic_string& staticDataStorageBuffer;
            const cx_string_view parentSpelling;
            rsl::dynamic_string attributeArrayBuffer{};
            rsl::size_type attributeIndex = 0ull;
        } attributeDataContext{
            .staticDataStorageBuffer = staticDataStorageBuffer,
            .parentSpelling = cx_string_view(clang_getCursorSpelling(cursor)),
        };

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
                    rsl::format_to(staticStorageName, "{}_attrib{}", context->parentSpelling.value(), context->attributeIndex);

                    rsl::format_to(
                            context->staticDataStorageBuffer,
                            "constexpr static {} {}={}{};",
                            attributeType,
                            staticStorageName,
                            attribute.value(),
                            attributePostFix);

                    rsl::format_to(
                            context->attributeArrayBuffer,
                            "{{.type_id=\"{}\"_id128,.data=&{},.accessor=rfl::make_attribute_accessor<{}>(),}},",
                            rsl::hash_content(attributeType).value,
                            staticStorageName,
                            attributeType);

                    ++context->attributeIndex;
                }
            }
            return CXChildVisit_Continue;
        },
                &attributeDataContext);

        if (attributeDataContext.attributeIndex != 0ull)
        {
            rsl::format_to(contentBuffer, "{}_attributes", attributeDataContext.parentSpelling.value());

            rsl::format_to(
                    staticDataStorageBuffer,
                    "constexpr static rfl::attribute_data {}_attributes[] = {{",
                    attributeDataContext.parentSpelling.value());
            staticDataStorageBuffer.append(attributeDataContext.attributeArrayBuffer);
            staticDataStorageBuffer.append("};"_sv);
        }
        else
        {
            contentBuffer.append("{}"_sv);
        }
    }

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

        void generate_data_members(CXCursor cursor, rsl::dynamic_string& contentBuffer, rsl::dynamic_string& staticDataStorageBuffer, rsl::dynamic_string& privateMemberAccessorsBuffer)
        {
            struct data_members_context
            {
                rsl::dynamic_string& staticDataStorageBuffer;
                rsl::dynamic_string& privateMemberAccessorsBuffer;
                rsl::dynamic_string fieldsArrayBuffer{};
                rsl::size_type fieldCount = 0ull;
            } dataMemberContext{ .staticDataStorageBuffer = staticDataStorageBuffer,
                                 .privateMemberAccessorsBuffer = privateMemberAccessorsBuffer };

            clang_visitChildren(
                    cursor,
                    [](CXCursor cursor, CXCursor parentCursor, CXClientData ctx)
                    {
                        if (clang_getCursorKind(cursor) == CXCursor_FieldDecl)
                        {
                            data_members_context* context = static_cast<data_members_context*>(ctx);
                            context->fieldsArrayBuffer.append("{.name=\""_sv);
                            const cx_string_view fieldName(clang_getCursorSpelling(cursor));
                            context->fieldsArrayBuffer.append(fieldName.value());
                            context->fieldsArrayBuffer.append("\"_sv,.attributes="_sv);
                            generate_attribute_static_data(cursor, context->fieldsArrayBuffer, context->staticDataStorageBuffer);
                            context->fieldsArrayBuffer.append(","_sv);

                            const CX_CXXAccessSpecifier accessSpecifier = clang_getCXXAccessSpecifier(cursor);
                            if (accessSpecifier != CX_CXXAccessSpecifier::CX_CXXInvalidAccessSpecifier)
                            {
                                context->fieldsArrayBuffer.append(".access_spec=rfl::access_spec_type::"_sv);
                                context->fieldsArrayBuffer.append(get_access_specifier_spelling(accessSpecifier));
                                context->fieldsArrayBuffer.append("_access,"_sv);
                            }

                            if (accessSpecifier == CX_CXXPrivate || accessSpecifier == CX_CXXProtected)
                            {
                                rsl::dynamic_string fullParentName;
                                append_reconstructed_type_name(fullParentName, clang_getCursorType(parentCursor), false);
                                rsl::dynamic_string privateAccessorName =
                                        rsl::join_strings_with(rsl::split_string_at(fullParentName, ':', true), '_') + '_' +
                                        fieldName.value();

                                format_to(context->privateMemberAccessorsBuffer,
                                        "template<>struct rfl::internal::private_accessor<&::{}::{}>::accessor{{friend reference_any "
                                        "get_{}(reference_any obj){{return "
                                        "make_reference_any(obj.cast<{}>()->*memberPtr);}}}};reference_any "
                                        "rfl::internal::get_{}(reference_any);",
                                        fullParentName, fieldName.value(), privateAccessorName, fullParentName, privateAccessorName);
                                format_to(
                                        context->fieldsArrayBuffer,
                                        ".accessor=rfl::make_data_member_accessor<&rfl::internal::get_{}>(),}},",
                                        privateAccessorName);
                            }
                            else
                            {
                                context->fieldsArrayBuffer.append(".accessor=rfl::make_data_member_accessor<&::"_sv);
                                append_reconstructed_type_name(context->fieldsArrayBuffer, clang_getCursorType(parentCursor), false);
                                format_to(context->fieldsArrayBuffer, "::{}>(),}},", fieldName.value());
                            }
                            ++context->fieldCount;
                        }
                        return CXChildVisit_Continue;
                    },
                    &dataMemberContext);

            if (dataMemberContext.fieldCount != 0ull)
            {
                contentBuffer.append("fields_data");

                staticDataStorageBuffer.append("constexpr static rfl::data_member fields_data[]={");
                staticDataStorageBuffer.append(dataMemberContext.fieldsArrayBuffer);
                staticDataStorageBuffer.append("};"_sv);
            }
            else
            {
                contentBuffer.append("{}"_sv);
            }
        }

        void generate_member_functions(
                CXCursor cursor,
                rsl::dynamic_string& contentBuffer,
                rsl::dynamic_string& staticDataStorageBuffer,
                rsl::dynamic_string& privateMemberAccessorsBuffer)
        {
            struct member_functions_context
            {
                rsl::dynamic_string& staticDataStorageBuffer;
                rsl::dynamic_string& privateMemberAccessorsBuffer;
                rsl::dynamic_string functionsArrayBuffer{};
                rsl::size_type functionCount = 0ull;
            } memberFunctionsContext{ .staticDataStorageBuffer = staticDataStorageBuffer,
                                      .privateMemberAccessorsBuffer = privateMemberAccessorsBuffer };

            clang_visitChildren(
                    cursor,
                    [](CXCursor cursor, CXCursor parentCursor, CXClientData ctx)
                    {
                        if (clang_getCursorKind(cursor) == CXCursor_CXXMethod)
                        {
                            member_functions_context* context = static_cast<member_functions_context*>(ctx);
                            context->functionsArrayBuffer.append("{.name=\""_sv);
                            const cx_string_view functionName(clang_getCursorSpelling(cursor));
                            context->functionsArrayBuffer.append(functionName.value());
                            context->functionsArrayBuffer.append("\"_sv,.attributes="_sv);
                            generate_attribute_static_data(cursor, context->functionsArrayBuffer, context->staticDataStorageBuffer);
                            context->functionsArrayBuffer.append(","_sv);

                            const CX_CXXAccessSpecifier accessSpecifier = clang_getCXXAccessSpecifier(cursor);
                            if (accessSpecifier != CX_CXXAccessSpecifier::CX_CXXInvalidAccessSpecifier)
                            {
                                context->functionsArrayBuffer.append(".access_spec=rfl::access_spec_type::"_sv);
                                context->functionsArrayBuffer.append(get_access_specifier_spelling(accessSpecifier));
                                context->functionsArrayBuffer.append("_access,"_sv);
                            }

                            if (accessSpecifier == CX_CXXPrivate || accessSpecifier == CX_CXXProtected)
                            {
                                rsl::dynamic_string fullParentName;
                                append_reconstructed_type_name(fullParentName, clang_getCursorType(parentCursor), false);
                                rsl::dynamic_string privateAccessorName =
                                        rsl::join_strings_with(rsl::split_string_at(fullParentName, ':', true), '_') + '_' +
                                        functionName.value();

                                
                                const CXType functionType = clang_getCursorType(cursor);
                                const int numArgs = clang_getNumArgTypes(functionType);
                                format_to(context->privateMemberAccessorsBuffer,
                                        "template<>struct rfl::internal::private_accessor<&::{}::{}>::accessor{{friend reference_any "
                                        "invoke_{}(reference_any obj, array_view<reference_any>{}){{return "
                                        "make_reference_any((obj.cast<{}>()->*memberPtr)(",
                                        fullParentName,
                                        functionName.value(),
                                        privateAccessorName,
                                        numArgs == 0 ? ""_sv : " params"_sv,
                                        fullParentName);
                                                                
                                for (int i = 0; i < numArgs; ++i)
                                {
                                    format_to(context->privateMemberAccessorsBuffer, "*params[{}].cast<", i);
                                    append_reconstructed_type_name(
                                            context->privateMemberAccessorsBuffer, clang_getArgType(functionType, i));
                                    context->privateMemberAccessorsBuffer.append(">()"_sv);

                                    if (i != (numArgs - 1))
                                    {
                                        context->privateMemberAccessorsBuffer.append(',');
                                    }
                                }

                                format_to(
                                        context->privateMemberAccessorsBuffer,
                                        "));}}}};reference_any rfl::internal::invoke_{}(reference_any, array_view<reference_any>);",
                                        privateAccessorName);

                                format_to(
                                        context->functionsArrayBuffer,
                                        ".accessor=rfl::make_member_function_accessor<&rfl::internal::invoke_{}>(),}},",
                                        privateAccessorName);
                            }
                            else
                            {
                                context->functionsArrayBuffer.append(".accessor=rfl::make_member_function_accessor<&::"_sv);
                                append_reconstructed_type_name(
                                        context->functionsArrayBuffer, clang_getCursorType(parentCursor), false);
                                format_to(context->functionsArrayBuffer, "::{}>(),}},", functionName.value());
                            }
                            ++context->functionCount;
                        }
                        return CXChildVisit_Continue;
                    },
                    &memberFunctionsContext);

            if (memberFunctionsContext.functionCount != 0ull)
            {
                contentBuffer.append("functions_data");

                staticDataStorageBuffer.append("constexpr static rfl::member_function functions_data[]={");
                staticDataStorageBuffer.append(memberFunctionsContext.functionsArrayBuffer);
                staticDataStorageBuffer.append("};"_sv);
            }
            else
            {
                contentBuffer.append("{}"_sv);
            }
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

        rsl::dynamic_string classDataBuffer;

        classDataBuffer.append("template<>struct type_info<::"_sv);
        append_reconstructed_type_name(classDataBuffer, clang_getCursorType(cursor), false);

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
        classDataBuffer.append(">{private:"_sv);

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

        classContentBuffer.append("constexpr static array_view<const rrfl::attribute_data> attributes="_sv);
        generate_attribute_static_data(cursor, classContentBuffer, classDataBuffer);
        classContentBuffer.append(";constexpr static array_view<const rrfl::data_member> fields="_sv);
        generate_data_members(cursor, classContentBuffer, classDataBuffer, contentBuffer);
        classContentBuffer.append(";constexpr static array_view<const rrfl::member_function> functions="_sv);
        generate_member_functions(cursor, classContentBuffer, classDataBuffer, contentBuffer);
        classContentBuffer.append(';');

        contentBuffer.append(classDataBuffer);
        contentBuffer.append(classContentBuffer);
        contentBuffer.append("};"_sv);

        return rsl::okay;
    }

    namespace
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
                        if (rsl::result<void> result = generate_class_static_data(
                                    context->contentBuffer, cursor, context->scopes, context->signatureHashCache);
                            result.has_errors())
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

        rsl::result<void> write_reflection_file_header(rsl::dynamic_string& contentBuffer, const rfs::view& sourceFile)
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
    } // namespace

    rsl::result<void> generate_static_data(
            CXTranslationUnit translationUnit, const rfs::view& sourceFile, rfs::view& outputFile, rsl::dynamic_string& contentBuffer)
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

        if (rsl::result<void> result = write_reflection_file_header(contentBuffer, sourceFile); result.has_errors())
        {
            return result.propagate();
        }

        rsl::dynamic_array<cx_string_view> scopes;
        scopes.reserve(4ull);
        generator_context context{ .contentBuffer = contentBuffer, .result = {}, .scopes = scopes };
        clang_visitChildren(cursor, [](CXCursor cursor, CXCursor, CXClientData ctx) {
            return visit_translation_unit(cursor, { static_cast<generator_context*>(ctx) });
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
} // namespace rrg
