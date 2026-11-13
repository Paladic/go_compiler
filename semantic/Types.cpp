#include "Analyzer.h"

#include <algorithm>
#include <unordered_set>
#include <utility>

using namespace Semantic;

TypeId Analyzer::Pointer(TypeId base, const AstNode* node) {
    const auto found = pointers.find(base);
    if (found != pointers.end()) return found->second;
    const TypeId pointer = NewType(TypeKind::Pointer, node);
    context.types[pointer].base = base;
    if (base) pointers.emplace(base, pointer);
    return pointer;
}

TypeId Analyzer::ResolveQualifiedType(const AstNode& node, ScopeId scope, std::size_t at) {
    const auto& qualifier = *node.children.front();
    const auto& member = *node.children.back();
    const auto packageName = Reference(qualifier, scope, at, true);
    if (packageName && context.symbols[packageName].kind != SymbolKind::Import) {
        Error(qualifier, "'" + qualifier.text + "' is not a package");
        return 0;
    }
    if (!packageName && !implicitImport && !dotImport) return 0;
    Defer(node, "qualified type requires external package information");
    const auto id = NewType(TypeKind::External, &node, qualifier.text + "." + member.text);
    Info(member, scope).type = id;
    return id;
}

TypeId Analyzer::Instantiate(const AstNode& node, TypeId origin, const AstNode& arguments,
                             ScopeId scope, std::size_t at) {
    std::vector<TypeId> types;
    const auto& list = arguments.kind == K::TypeArguments ? arguments.children : node.children;
    if (arguments.kind == K::TypeArguments) {
        for (const auto* item : list) types.push_back(TypeExpression(*item, scope, at));
    } else {
        types.push_back(TypeExpression(arguments, scope, at));
    }
    const auto id = NewType(TypeKind::Instance, &node);
    context.types[id].base = origin;
    context.types[id].arguments = std::move(types);
    Defer(node, "generic argument constraints, inference and substitution are pending");
    return id;
}

TypeId Analyzer::TypeExpression(const AstNode& input, ScopeId scope, std::size_t at) {
    const auto& node = Unparen(input);
    TypeId type = 0;
    if (node.kind == K::Identifier) {
        const auto symbol = Reference(node, scope, at);
        if (symbol) {
            const auto& entry = context.symbols[symbol];
            if (entry.kind != SymbolKind::Type && entry.kind != SymbolKind::TypeParameter) {
                Error(node, "'" + entry.name + "' is not a type");
            } else {
                type = entry.type;
            }
        } else if (node.text == "_") {
            Error(node, "blank identifier cannot denote a type");
        }
    } else if (node.kind == K::Selector && node.children.front()->kind == K::Identifier) {
        type = ResolveQualifiedType(node, scope, at);
    } else if (node.kind == K::Unary && node.text == "*") {
        type = Pointer(TypeExpression(*node.children.front(), scope, at), &node);
    } else if (node.kind == K::IndexOrInstantiation || node.kind == K::Instantiation) {
        const TypeId origin = TypeExpression(*node.children.front(), scope, at);
        type = Instantiate(node, origin, *node.children.back(), scope, at);
        Info(node, scope).role = ReferenceKind::Instantiation;
    } else if (ExplicitType(node)) {
        type = ReadType(node, scope, at);
    } else {
        Error(node, "expected a type name or type expression");
        Expr(node, scope, at);
    }
    Info(input, scope).type = type;
    return type;
}

TypeId Analyzer::ReadType(const AstNode& node, ScopeId scope, std::size_t at) {
    if (const auto found = typeNodes.find(node.id); found != typeNodes.end()) return found->second;
    TypeId type = 0;
    switch (node.kind) {
        case K::Parenthesized:
            type = ReadType(*node.children.front(), scope, at);
            break;
        case K::NamedType: {
            type = TypeExpression(*node.children.front(), scope, at);
            if (node.children.size() == 2) type = Instantiate(node, type, *node.children.back(), scope, at);
            break;
        }
        case K::PointerType:
            type = Pointer(ReadType(*node.children.front(), scope, at), &node);
            break;
        case K::ArrayType: case K::InferredArrayType: {
            const TypeId element = ReadType(*node.children.back(), scope, at);
            type = NewType(TypeKind::Array, &node);
            context.types[type].base = element;
            if (node.kind == K::ArrayType) {
                const auto& length = *node.children.front();
                const auto value = Evaluate(length, Declaration{&node, scope, nullptr, &length, {}, at});
                context.types[type].arrayLength = At(length);
                if (value.known && (value.kind == ValueKind::Integer || value.kind == ValueKind::Rune)) {
                    context.types[type].length = value.value;
                    if (value.value.front() == '-') Error(length, "array length is negative");
                    else if (!FitsInteger(value.value, "int64")) Error(length, "array length is not representable as int");
                    else if (!FitsInteger(value.value, "int32")) Defer(length, "array length depends on target int width");
                } else if (value.known) {
                    Error(length, "array length must be an integer constant");
                } else {
                    Defer(length, "array length requires constant evaluation");
                }
            } else {
                Defer(node, "inferred array length requires checking literal elements");
            }
            break;
        }
        case K::SliceType: case K::ChannelType: case K::Approximation: {
            const TypeId base = ReadType(*node.children.front(), scope, at);
            const auto kind = node.kind == K::SliceType ? TypeKind::Slice
                : node.kind == K::ChannelType ? TypeKind::Channel : TypeKind::Approximation;
            type = NewType(kind, &node);
            context.types[type].base = base;
            if (kind == TypeKind::Channel) context.types[type].direction = node.text;
            break;
        }
        case K::MapType: {
            const TypeId key = ReadType(*node.children.front(), scope, at);
            const TypeId element = ReadType(*node.children.back(), scope, at);
            type = NewType(TypeKind::Map, &node);
            context.types[type].key = key;
            context.types[type].base = element;
            const TypeId underlying = context.Underlying(key);
            if (underlying && context.types[underlying].kind != TypeKind::Basic
                && context.types[underlying].kind != TypeKind::Pointer) {
                Defer(node, "map key comparability requires type checking");
            }
            break;
        }
        case K::StructType:
            type = NewType(TypeKind::Struct, &node);
            ReadStruct(type, node, scope, at);
            break;
        case K::InterfaceType:
            type = NewType(TypeKind::Interface, &node);
            ReadInterface(type, node, scope, at);
            break;
        case K::FunctionType:
            type = Signature(*node.children.front(), scope, at, true);
            break;
        case K::TypeUnion: {
            std::vector<TypeId> terms;
            for (const auto* item : node.children) terms.push_back(ReadType(*item, scope, at));
            type = NewType(TypeKind::Union, &node);
            context.types[type].arguments = std::move(terms);
            Defer(node, "validity and intersection of type sets are pending");
            break;
        }
        default:
            type = TypeExpression(node, scope, at);
            break;
    }
    typeNodes.emplace(node.id, type);
    Info(node, scope).type = type;
    return type;
}

void Analyzer::ReadStruct(TypeId id, const AstNode& node, ScopeId scope, std::size_t at) {
    const auto members = context.AddScope(ScopeKind::Members, scope, At(node));
    context.types[id].memberScope = members;
    for (const auto* field : node.children) {
        const auto* names = Child(*field, K::Names);
        const auto& typeNode = *(names ? field->children[1] : field->children.front());
        const auto type = ReadType(typeNode, scope, at);
        const auto* tagNode = Child(*field, K::StructTag);
        const std::string tag = tagNode ? DecodeString(*tagNode->children.front()).value_or("") : "";
        Info(*field, members).type = type;
        if (names) {
            for (const auto* name : names->children) {
                const auto symbol = Declare(*name, members, SymbolKind::Field, type);
                if (symbol) context.types[id].fields.push_back({symbol, tag, false});
            }
        } else {
            const auto& embedded = typeNode.kind == K::PointerType ? *typeNode.children.front() : typeNode;
            const auto& name = *embedded.children.front();
            const auto& identifier = name.kind == K::Selector ? *name.children.back() : name;
            const auto symbol = context.Declare({identifier.text, SymbolKind::Field, members, At(*field), type, 0, {}, false});
            if (!symbol) Error(identifier, "duplicate field '" + identifier.text + "'");
            else context.types[id].fields.push_back({symbol, tag, true});
            Defer(*field, "embedded type rules and promoted members are pending");
        }
    }
}

void Analyzer::ReadInterface(TypeId id, const AstNode& node, ScopeId scope, std::size_t at) {
    const auto members = context.AddScope(ScopeKind::Members, scope, At(node));
    context.types[id].memberScope = members;
    for (const auto* item : node.children) {
        if (item->kind == K::InterfaceMethod) {
            const auto type = Signature(*item->children.back(), scope, at, true);
            const auto symbol = Declare(*item->children.front(), members, SymbolKind::Method, type);
            if (symbol) context.types[id].methods.push_back(symbol);
        } else {
            const auto type = ReadType(*item, scope, at);
            context.types[id].arguments.push_back(type);
            Defer(*item, "embedded interfaces and type sets require type checking");
        }
    }
}

std::vector<TypeId> Analyzer::TypeParameters(const AstNode* list, ScopeId scope) {
    std::vector<TypeId> result;
    if (!list) return result;
    std::vector<std::pair<TypeId, const AstNode*>> constraints;
    for (const auto* group : list->children) {
        for (const auto* name : group->children.front()->children) {
            const auto id = NewType(TypeKind::Parameter, name, name->text);
            Declare(*name, scope, SymbolKind::TypeParameter, id);
            result.push_back(id);
            constraints.emplace_back(id, group->children.back());
        }
    }
    for (const auto& [id, constraint] : constraints) {
        const auto base = ReadType(*constraint, scope, constraint->range.begin);
        context.types[id].base = base;
    }
    return result;
}

std::vector<Parameter> Analyzer::Parameters(const AstNode* list, ScopeId scope, std::size_t at) {
    std::vector<Parameter> result;
    if (!list) return result;
    for (const auto* parameter : list->children) {
        const auto* names = Child(*parameter, K::Names);
        const bool variadic = parameter->kind == K::VariadicParameter;
        const auto type = ReadType(*parameter->children.back(), scope, at);
        if (names) {
            for (const auto* name : names->children) result.push_back({name->text, type, 0, At(*name), variadic});
        } else {
            result.push_back({{}, type, 0, At(*parameter), variadic});
        }
    }
    return result;
}

void Analyzer::BindParameters(std::vector<Parameter>& items, const AstNode* list, ScopeId scope, SymbolKind kind) {
    if (!list) return;
    std::size_t index = 0;
    for (const auto* parameter : list->children) {
        const auto* names = Child(*parameter, K::Names);
        if (names) {
            for (const auto* name : names->children) {
                auto& item = items[index++];
                TypeId variableType = item.type;
                if (item.variadic) {
                    variableType = NewType(TypeKind::Slice, parameter);
                    context.types[variableType].base = item.type;
                }
                item.symbol = Declare(*name, scope, kind, variableType);
            }
        } else {
            ++index;
        }
    }
}

TypeId Analyzer::Signature(const AstNode& node, ScopeId scope, std::size_t at, bool ownScope) {
    if (ownScope) scope = context.AddScope(ScopeKind::Signature, scope, At(node));
    const auto* inputs = Child(node, K::Parameters);
    const auto* outputs = Child(node, K::Results);
    auto parameters = Parameters(inputs, scope, at);
    auto results = Parameters(outputs, scope, at);
    if (ownScope) {
        BindParameters(parameters, inputs, scope, SymbolKind::Parameter);
        BindParameters(results, outputs, scope, SymbolKind::Result);
    }
    const auto type = NewType(TypeKind::Function, &node);
    context.types[type].parameters = std::move(parameters);
    context.types[type].results = std::move(results);
    Info(node, scope).type = type;
    return type;
}

void Analyzer::RegisterReceiver(FunctionId id, const AstNode& receiver, ScopeId lookup) {
    const auto scope = context.functions[id].scope;
    const auto& original = Unparen(*receiver.children.back());
    const bool pointer = original.kind == K::PointerType;
    const auto& named = pointer ? Unparen(*original.children.front()) : original;
    const auto origin = TypeExpression(*named.children.front(), lookup, receiver.range.begin);
    const auto base = context.Canonical(origin);
    auto type = origin;
    if (const auto* arguments = Child(named, K::TypeArguments)) {
        std::vector<TypeId> parameters;
        const auto& names = arguments->children.front()->children;
        const auto constraints = base ? context.types[base].typeParameters : std::vector<TypeId>{};
        for (std::size_t i = 0; i < names.size(); ++i) {
            const auto* name = names[i];
            const auto parameter = NewType(TypeKind::Parameter, name, name->text);
            if (i < constraints.size()) context.types[parameter].base = context.types[constraints[i]].base;
            Declare(*name, scope, SymbolKind::TypeParameter, parameter);
            parameters.push_back(parameter);
        }
        type = NewType(TypeKind::Instance, &named);
        context.types[type].base = origin;
        context.types[type].arguments = std::move(parameters);
        if (base && constraints.size() != names.size()) Error(named, "receiver has the wrong number of type parameters");
        Defer(named, "generic receiver substitutions are pending");
    } else if (base && !context.types[base].typeParameters.empty()) {
        Error(named, "generic receiver requires type parameter names");
    }
    if (pointer) type = Pointer(type, &original);
    const auto underlying = context.Underlying(base);
    if (base && (context.types[base].kind != TypeKind::Named
        || (underlying && (context.types[underlying].kind == TypeKind::Interface
                           || context.types[underlying].kind == TypeKind::Pointer)))) {
        Error(named, "method receiver must have a local defined base type that is neither a pointer nor an interface");
    }
    context.functions[id].receiverBase = base;
    const auto* name = receiver.children.size() == 2 ? receiver.children.front() : nullptr;
    context.functions[id].receiver = {name ? name->text : "", type, 0, At(name ? *name : receiver), false};
    Info(receiver, scope).type = type;
}

FunctionId Analyzer::RegisterFunction(const AstNode& node, ScopeId parent, SymbolId symbol) {
    const auto id = context.functions.size();
    const auto scope = context.AddScope(ScopeKind::Function, parent, At(node), id);
    context.functions.push_back({symbol, 0, scope, 0, {}, At(node)});
    const auto* receiver = Child(node, K::Receiver);
    if (receiver) RegisterReceiver(id, *receiver, parent);
    const auto* generics = Child(node, K::TypeParameters);
    auto typeParameters = TypeParameters(generics, scope);
    if (generics) Defer(*generics, "type parameter constraints and substitutions require type checking");

    const auto& signatureNode = *Child(node, K::Signature);
    const auto signature = Signature(signatureNode, scope, node.range.begin);
    context.functions[id].signature = signature;
    context.types[signature].typeParameters = std::move(typeParameters);
    auto parameters = context.types[signature].parameters;
    auto results = context.types[signature].results;
    if (receiver && receiver->children.size() == 2) {
        const auto type = context.functions[id].receiver.type;
        context.functions[id].receiver.symbol = Declare(*receiver->children.front(), scope, SymbolKind::Receiver, type);
    }
    BindParameters(parameters, Child(signatureNode, K::Parameters), scope, SymbolKind::Parameter);
    BindParameters(results, Child(signatureNode, K::Results), scope, SymbolKind::Result);
    context.types[signature].parameters = std::move(parameters);
    context.types[signature].results = std::move(results);

    if (receiver) {
        const auto& name = *node.children[1];
        const TypeId owner = context.functions[id].receiverBase;
        ScopeId members = owner && context.types[owner].kind == TypeKind::Named ? context.types[owner].memberScope : 0;
        if (!members) {
            members = context.AddScope(ScopeKind::Members, parent, At(node));
            if (owner && context.types[owner].kind == TypeKind::Named) context.types[owner].memberScope = members;
        }
        const auto underlying = context.Underlying(owner);
        if (underlying && context.types[underlying].kind == TypeKind::Struct) {
            if (context.FindLocal(context.types[underlying].memberScope, name.text)) {
                Error(name, "method '" + name.text + "' conflicts with a field");
            }
        }
        symbol = Declare(name, members, SymbolKind::Method, signature);
        context.functions[id].symbol = symbol;
        if (symbol && owner && context.types[owner].kind == TypeKind::Named && name.text != "_") {
            context.types[owner].methods.push_back(symbol);
        }
    } else if (symbol) {
        context.symbols[symbol].type = signature;
        Info(*node.children.front(), package).type = signature;
        if (context.symbols[symbol].name == "init"
            && (!context.types[signature].parameters.empty() || !context.types[signature].results.empty() || generics)) {
            Error(node, "init must have no parameters or results");
        }
    }
    if (Child(node, K::Block) && !context.types[signature].results.empty()) {
        Defer(node, "function termination and result compatibility are pending");
    }
    Info(node, scope).type = signature;
    return id;
}

void Analyzer::CheckTypeCycles() {
    for (const auto& [symbol, declaration] : declarations) {
        if (context.symbols[symbol].kind != SymbolKind::Type) continue;
        const auto origin = context.symbols[symbol].type;
        const bool alias = context.types[origin].kind == TypeKind::Alias;
        std::vector<TypeId> pending{context.types[origin].base};
        std::unordered_set<TypeId> visited;
        while (!pending.empty()) {
            const auto id = pending.back();
            pending.pop_back();
            if (!id || !visited.insert(id).second) continue;
            if (id == origin) {
                Error(*declaration.definition, "recursive type definition involving '" + context.symbols[symbol].name + "'");
                break;
            }
            const auto& type = context.types[id];
            switch (type.kind) {
                case TypeKind::Named:
                    if (alias) break;
                    [[fallthrough]];
                case TypeKind::Alias: case TypeKind::Array:
                    pending.push_back(type.base);
                    break;
                case TypeKind::Struct:
                    for (const auto& field : type.fields) pending.push_back(context.symbols[field.symbol].type);
                    break;
                case TypeKind::Interface:
                    pending.insert(pending.end(), type.arguments.begin(), type.arguments.end());
                    break;
                case TypeKind::Pointer: case TypeKind::Slice: case TypeKind::Channel: case TypeKind::Map:
                    if (alias) {
                        pending.push_back(type.base);
                        pending.push_back(type.key);
                    }
                    break;
                case TypeKind::Function:
                    if (alias) {
                        for (const auto& item : type.parameters) pending.push_back(item.type);
                        for (const auto& item : type.results) pending.push_back(item.type);
                    }
                    break;
                default: break;
            }
        }
    }
}
