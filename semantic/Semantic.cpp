#include "Semantic.h"
#include <utility>

using namespace Semantic;

ScopeId Context::AddScope(ScopeKind kind, ScopeId parent, Site declaration, FunctionId function) {
    scopes.push_back({kind, parent, declaration, function ? function : scopes[parent].function, {}, {}});
    return scopes.size() - 1;
}

SymbolId Context::Declare(Symbol symbol, bool bind) {
    auto& scope = scopes[symbol.scope];
    const SymbolId id = symbols.size();
    if (bind && symbol.name != "_" && !scope.bindings.emplace(symbol.name, id).second) return 0;
    symbols.push_back(std::move(symbol));
    scope.symbols.push_back(id);
    return id;
}

SymbolId Context::FindLocal(ScopeId scope, const std::string& name) const {
    const auto& bindings = scopes[scope].bindings;
    const auto found = bindings.find(name);
    return found == bindings.end() ? 0 : found->second;
}

SymbolId Context::Lookup(ScopeId scope, const std::string& name, std::size_t at) const {
    for (; scope; scope = scopes[scope].parent) {
        const SymbolId id = FindLocal(scope, name);
        if (id && symbols[id].visibleFrom <= at) return id;
    }
    return 0;
}

TypeId Context::AddType(Type type) {
    types.push_back(std::move(type));
    return types.size() - 1;
}

TypeId Context::Canonical(TypeId type) const {
    for (std::size_t steps = 0; type && steps < types.size(); ++steps) {
        if (types[type].kind != TypeKind::Alias) return type;
        type = types[type].base;
    }
    return 0;
}

TypeId Context::Underlying(TypeId type) const {
    for (std::size_t steps = 0; type && steps < types.size(); ++steps) {
        const auto kind = types[type].kind;
        if (kind != TypeKind::Named && kind != TypeKind::Alias) return type;
        type = types[type].base;
    }
    return 0;
}

Status Context::Result() const {
    if (!analyzed) return Status::NotAnalyzed;
    for (const auto& diagnostic : diagnostics) {
        if (diagnostic.severity == Severity::Error) return Status::Error;
    }
    return diagnostics.empty() ? Status::Checked : Status::Incomplete;
}

std::string_view Semantic::Name(SymbolKind kind) {
    switch (kind) {
        case SymbolKind::Variable: return "Variable";
        case SymbolKind::Constant: return "Constant";
        case SymbolKind::Function: return "Function";
        case SymbolKind::Method: return "Method";
        case SymbolKind::Type: return "Type";
        case SymbolKind::TypeParameter: return "TypeParameter";
        case SymbolKind::Parameter: return "Parameter";
        case SymbolKind::Result: return "Result";
        case SymbolKind::Receiver: return "Receiver";
        case SymbolKind::Field: return "Field";
        case SymbolKind::Import: return "Import";
        case SymbolKind::Builtin: return "Builtin";
    }
    return "Unknown";
}

std::string_view Semantic::Name(ScopeKind kind) {
    switch (kind) {
        case ScopeKind::Universe: return "Universe";
        case ScopeKind::Package: return "Package";
        case ScopeKind::File: return "File";
        case ScopeKind::Function: return "Function";
        case ScopeKind::Signature: return "Signature";
        case ScopeKind::TypeParameters: return "TypeParameters";
        case ScopeKind::Block: return "Block";
        case ScopeKind::If: return "If";
        case ScopeKind::For: return "For";
        case ScopeKind::Switch: return "Switch";
        case ScopeKind::Case: return "Case";
        case ScopeKind::Members: return "Members";
    }
    return "Unknown";
}

std::string_view Semantic::Name(TypeKind kind) {
    switch (kind) {
        case TypeKind::Basic: return "Basic";
        case TypeKind::Untyped: return "Untyped";
        case TypeKind::Named: return "Named";
        case TypeKind::Alias: return "Alias";
        case TypeKind::Pointer: return "Pointer";
        case TypeKind::Array: return "Array";
        case TypeKind::Slice: return "Slice";
        case TypeKind::Struct: return "Struct";
        case TypeKind::Interface: return "Interface";
        case TypeKind::Function: return "Function";
        case TypeKind::Channel: return "Channel";
        case TypeKind::Map: return "Map";
        case TypeKind::Parameter: return "Parameter";
        case TypeKind::Instance: return "Instance";
        case TypeKind::Union: return "Union";
        case TypeKind::Approximation: return "Approximation";
        case TypeKind::External: return "External";
    }
    return "Unknown";
}

std::string_view Semantic::Name(ValueKind kind) {
    switch (kind) {
        case ValueKind::Unknown: return "Unknown";
        case ValueKind::Integer: return "Integer";
        case ValueKind::Rune: return "Rune";
        case ValueKind::Float: return "Float";
        case ValueKind::Complex: return "Complex";
        case ValueKind::String: return "String";
        case ValueKind::Boolean: return "Boolean";
    }
    return "Unknown";
}

std::string_view Semantic::Name(ReferenceKind kind) {
    switch (kind) {
        case ReferenceKind::Unresolved: return "Unresolved";
        case ReferenceKind::Declaration: return "Declaration";
        case ReferenceKind::Value: return "Value";
        case ReferenceKind::Type: return "Type";
        case ReferenceKind::Member: return "Member";
        case ReferenceKind::Blank: return "Blank";
        case ReferenceKind::Call: return "Call";
        case ReferenceKind::Conversion: return "Conversion";
        case ReferenceKind::Index: return "Index";
        case ReferenceKind::Instantiation: return "Instantiation";
    }
    return "Unknown";
}

std::string_view Semantic::Name(Status kind) {
    switch (kind) {
        case Status::Checked: return "Checked";
        case Status::Incomplete: return "Incomplete";
        case Status::Error: return "Error";
        case Status::NotAnalyzed: return "NotAnalyzed";
    }
    return "Unknown";
}

namespace {
    std::string Format(const Context& context, TypeId id, unsigned depth);

    std::string ParameterList(const Context& context, const std::vector<Parameter>& list, unsigned depth) {
        std::string text;
        for (const auto& item : list) {
            if (!text.empty()) text += ", ";
            if (!item.name.empty()) text += item.name + " ";
            if (item.variadic) text += "...";
            text += Format(context, item.type, depth);
        }
        return "(" + text + ")";
    }

    std::string Format(const Context& context, TypeId id, unsigned depth) {
        if (!id) return "unresolved";
        if (depth > 24) return "…";
        const auto& type = context.types[id];
        if (!type.name.empty()) return type.name;
        const auto child = [&](TypeId nested) { return Format(context, nested, depth + 1); };
        switch (type.kind) {
            case TypeKind::Pointer: return "*" + child(type.base);
            case TypeKind::Array: return "[" + (type.length.empty() ? "?" : type.length) + "]" + child(type.base);
            case TypeKind::Slice: return "[]" + child(type.base);
            case TypeKind::Map: return "map[" + child(type.key) + "]" + child(type.base);
            case TypeKind::Channel: return type.direction + " " + child(type.base);
            case TypeKind::Struct: return "struct {…}";
            case TypeKind::Interface: return "interface {…}";
            case TypeKind::Function: {
                auto text = "func" + ParameterList(context, type.parameters, depth + 1);
                if (!type.results.empty()) text += " " + ParameterList(context, type.results, depth + 1);
                return text;
            }
            case TypeKind::Approximation: return "~" + child(type.base);
            case TypeKind::Instance: case TypeKind::Union: {
                std::string items;
                for (const TypeId item : type.arguments) {
                    if (!items.empty()) items += type.kind == TypeKind::Union ? " | " : ", ";
                    items += child(item);
                }
                return type.kind == TypeKind::Union ? items : child(type.base) + "[" + items + "]";
            }
            default: return std::string(Name(type.kind));
        }
    }
}

std::string Semantic::Describe(const Context& context, TypeId type) {
    return Format(context, type, 0);
}
