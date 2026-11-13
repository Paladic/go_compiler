#include "Analyzer.h"

#include <algorithm>

using namespace Semantic;

namespace {
    ValueKind LiteralKind(K kind) {
        switch (kind) {
            case K::DecimalLiteral: case K::BinaryLiteral: case K::OctalLiteral: case K::HexLiteral:
                return ValueKind::Integer;
            case K::RuneLiteral: return ValueKind::Rune;
            case K::StringLiteral: case K::RawStringLiteral: return ValueKind::String;
            case K::FloatLiteral: case K::HexFloatLiteral: return ValueKind::Float;
            case K::ImaginaryLiteral: return ValueKind::Complex;
            default: return ValueKind::Unknown;
        }
    }

    bool Comparison(std::string_view op) {
        return op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=";
    }

    bool Numeric(ValueKind kind) {
        return kind == ValueKind::Integer || kind == ValueKind::Rune
            || kind == ValueKind::Float || kind == ValueKind::Complex;
    }

    enum class Scalar { Unknown, Boolean, String, Integer, Float, Complex };

    Scalar ScalarType(const Context& context, TypeId type) {
        const auto underlying = context.Underlying(type);
        if (!underlying) return Scalar::Unknown;
        const auto& entry = context.types[underlying];
        if (entry.kind != TypeKind::Basic && entry.kind != TypeKind::Untyped) return Scalar::Unknown;
        const auto& name = entry.name;
        if (name == "bool" || name == "untyped bool") return Scalar::Boolean;
        if (name == "string" || name == "untyped string") return Scalar::String;
        if (name == "untyped float" || name == "float32" || name == "float64") return Scalar::Float;
        if (name == "untyped complex" || name == "complex64" || name == "complex128") return Scalar::Complex;
        if (name == "untyped nil") return Scalar::Unknown;
        return Scalar::Integer;
    }

    bool SupportsBinary(Scalar type, std::string_view op) {
        const bool numeric = type == Scalar::Integer || type == Scalar::Float || type == Scalar::Complex;
        if (op == "==" || op == "!=") return true;
        if (Comparison(op)) return type == Scalar::Integer || type == Scalar::Float || type == Scalar::String;
        if (op == "&&" || op == "||") return type == Scalar::Boolean;
        if (op == "+") return numeric || type == Scalar::String;
        if (op == "-" || op == "*" || op == "/") return numeric;
        return type == Scalar::Integer;
    }
}

TypeId Analyzer::ValueType(ValueKind kind) const {
    switch (kind) {
        case ValueKind::Integer: return Builtin("untyped int");
        case ValueKind::Rune: return Builtin("untyped rune");
        case ValueKind::Float: return Builtin("untyped float");
        case ValueKind::Complex: return Builtin("untyped complex");
        case ValueKind::String: return Builtin("untyped string");
        case ValueKind::Boolean: return Builtin("untyped bool");
        default: return 0;
    }
}

TypeId Analyzer::DefaultType(TypeId type) const {
    if (!type || context.types[type].kind != TypeKind::Untyped) return type;
    if (type == Builtin("untyped int")) return Builtin("int");
    if (type == Builtin("untyped rune")) return Builtin("rune");
    if (type == Builtin("untyped float")) return Builtin("float64");
    if (type == Builtin("untyped complex")) return Builtin("complex128");
    if (type == Builtin("untyped string")) return Builtin("string");
    if (type == Builtin("untyped bool")) return Builtin("bool");
    return 0;
}

SymbolId Analyzer::FindMember(TypeId type, const std::string& name, bool fieldsOnly, bool& complete) const {
    complete = false;
    type = context.Canonical(type);
    if (!type) return 0;
    if (context.types[type].kind == TypeKind::Pointer) type = context.Canonical(context.types[type].base);
    if (!type) return 0;
    if (!fieldsOnly) {
        for (const auto id : context.types[type].methods) {
            if (context.symbols[id].name == name) return id;
        }
    }
    type = context.Underlying(type);
    if (!type) return 0;
    const auto& definition = context.types[type];
    if (definition.kind == TypeKind::Struct) {
        complete = true;
        for (const auto& field : definition.fields) {
            if (context.symbols[field.symbol].name == name && name != "_") return field.symbol;
            if (field.embedded) complete = false;
        }
    } else if (!fieldsOnly && definition.kind == TypeKind::Interface) {
        for (const auto id : definition.methods) if (context.symbols[id].name == name) return id;
        complete = definition.arguments.empty() && definition.name.empty();
    }
    return 0;
}

TypeId Analyzer::Selector(const AstNode& node, ScopeId scope, std::size_t at) {
    const auto& base = *node.children.front();
    const auto& member = *node.children.back();
    if (member.text == "_") {
        Error(member, "blank identifier cannot be a selector");
        return 0;
    }
    TypeId type = 0;
    SymbolId symbol = 0;
    if (base.kind == K::Identifier) {
        symbol = Reference(base, scope, at, true);
        type = symbol ? context.symbols[symbol].type : 0;
    } else if (ExplicitType(base)) {
        type = ReadType(base, scope, at);
        Info(base, scope).role = ReferenceKind::Type;
    } else {
        type = Expr(base, scope, at);
    }
    if ((symbol && context.symbols[symbol].kind == SymbolKind::Import) || (!type && implicitImport)) {
        Defer(node, "package selector requires exported package information");
        return 0;
    }
    bool complete;
    const auto id = FindMember(type, member.text, false, complete);
    if (id) {
        const auto& entry = context.symbols[id];
        if (context.nodes[base.id].role == ReferenceKind::Type) {
            if (entry.kind == SymbolKind::Field) {
                Error(member, "field selector requires a value");
                return 0;
            }
            Defer(node, "method expression receiver and signature adjustment are pending");
        }
        Info(member, scope) = {scope, id, entry.type, ReferenceKind::Member};
        Info(node, scope) = {scope, id, entry.type, ReferenceKind::Member};
        return entry.type;
    }
    if (complete) Error(member, "type " + Describe(context, type) + " has no member '" + member.text + "'");
    else Defer(member, "selector requires a resolved type or promoted member lookup");
    return 0;
}

TypeId Analyzer::Call(const AstNode& node, ScopeId scope, std::size_t at) {
    const auto& callee = *node.children.front();
    const TypeId type = ExplicitType(callee) ? ReadType(callee, scope, at) : Expr(callee, scope, at);
    const auto info = context.nodes[callee.id];
    const auto& arguments = node.children.back()->children;
    if (node.kind == K::Conversion || info.role == ReferenceKind::Type || ExplicitType(callee)) {
        for (const auto* argument : arguments) Expr(*argument, scope, at);
        if (arguments.size() != 1 || arguments.front()->kind == K::Spread) {
            Error(node, "conversion requires one value");
        } else if (context.nodes[arguments.front()->id].role == ReferenceKind::Type) {
            Error(*arguments.front(), "conversion requires a value");
        } else {
            Defer(node, "conversion validity and representability require type checking");
        }
        Info(node, scope).role = ReferenceKind::Conversion;
        return type;
    }

    const auto symbol = info.symbol;
    const auto builtin = symbol && context.symbols[symbol].kind == SymbolKind::Builtin
        ? context.symbols[symbol].name : std::string{};
    std::vector<TypeId> argumentTypes;
    argumentTypes.reserve(arguments.size());
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const auto& original = *arguments[i];
        const auto& argument = original.kind == K::Spread ? *original.children.front() : original;
        const auto argumentType = i == 0 && builtin == "make" && !ExplicitType(argument)
            ? TypeExpression(argument, scope, at) : Expr(argument, scope, at);
        argumentTypes.push_back(argumentType);
    }
    if (builtin.empty() && !type && !symbol) {
        Defer(node, "call or conversion is unresolved");
        return 0;
    }
    Info(node, scope).role = ReferenceKind::Call;
    if (!builtin.empty()) Defer(node, "builtin call restrictions require type checking");
    const auto first = argumentTypes.empty() ? 0 : argumentTypes.front();
    if (builtin == "make" || builtin == "append") return first;
    if (builtin == "new") {
        // The first argument may be a type or a value.
        if (first) return Pointer(DefaultType(first), &node);
        return 0;
    }
    if (builtin == "len" || builtin == "cap" || builtin == "copy") return Builtin("int");
    const auto underlying = context.Underlying(type);
    if (!underlying || context.types[underlying].kind != TypeKind::Function) {
        if (builtin.empty()) {
            const auto kind = underlying ? context.types[underlying].kind : TypeKind::External;
            if (kind == TypeKind::Instance || kind == TypeKind::Parameter || kind == TypeKind::External) {
                Defer(node, "call signature is unresolved");
            } else {
                Error(callee, "expression of type " + Describe(context, type) + " is not callable");
            }
        }
        return 0;
    }
    const auto& signature = context.types[underlying];
    const auto& parameters = signature.parameters;
    const auto& results = signature.results;
    const bool spread = !arguments.empty() && arguments.back()->kind == K::Spread;
    const auto& calleeExpression = Unparen(callee);
    const bool methodExpression = calleeExpression.kind == K::Selector
        && context.nodes[calleeExpression.children.front()->id].role == ReferenceKind::Type;
    if (!signature.typeParameters.empty() || methodExpression || info.role == ReferenceKind::Instantiation) {
        Defer(node, "call arguments require generic or method signature resolution");
    } else {
        const bool variadic = !parameters.empty() && parameters.back().variadic;
        const bool tupleCandidate = arguments.size() == 1 && !spread
            && Unparen(*arguments.front()).kind == K::Call
            && context.nodes[arguments.front()->id].role != ReferenceKind::Conversion;
        if (tupleCandidate) {
            const auto& inner = Unparen(*arguments.front());
            const auto innerType = context.Underlying(context.nodes[inner.children.front()->id].type);
            if (innerType && context.types[innerType].kind == TypeKind::Function
                && context.types[innerType].typeParameters.empty()) {
                if (context.types[innerType].results.empty()) {
                    Error(inner, "call does not return a value");
                    return results.size() == 1 ? results.front().type : 0;
                }
                argumentTypes.clear();
                for (const auto& result : context.types[innerType].results) argumentTypes.push_back(result.type);
            } else if (!argumentTypes.front()) {
                Defer(node, "call argument count depends on unresolved results");
                return results.size() == 1 ? results.front().type : 0;
            }
        }
        const auto count = argumentTypes.size();
        if (spread && !variadic) {
            Error(*arguments.back(), "cannot spread arguments to a non-variadic function");
        } else if (variadic && !spread ? count < parameters.size() - 1 : count != parameters.size()) {
            Error(node, "incorrect number of arguments in call");
        } else {
            bool checked = true;
            for (std::size_t i = 0; i < count; ++i) {
                const auto expected = parameters[std::min(i, parameters.size() - 1)].type;
                const auto& argument = *arguments[tupleCandidate ? 0 : i];
                if (spread && i + 1 == count) {
                    const auto& operand = *argument.children.front();
                    const auto slice = context.Underlying(argumentTypes[i]);
                    if (slice && context.types[slice].kind == TypeKind::Slice
                        && context.Canonical(context.types[slice].base) == context.Canonical(expected)) continue;
                    checked = false;
                    if (context.nodes[operand.id].role == ReferenceKind::Type) Error(operand, "call argument must be a value");
                } else {
                    checked &= CheckArgument(argument, argumentTypes[i], expected, !tupleCandidate || count == 1);
                }
            }
            if (!checked) Defer(node, "call argument assignability requires type checking");
        }
    }
    return results.size() == 1 ? results.front().type : 0;
}

bool Analyzer::CheckArgument(const AstNode& node, TypeId actual, TypeId expected, bool hasValue) {
    if (context.nodes[node.id].role == ReferenceKind::Type) {
        Error(node, "call argument must be a value");
        return true;
    }
    if (!actual || !expected) return false;
    if (context.Canonical(actual) && context.Canonical(actual) == context.Canonical(expected)) return true;
    if (ScalarType(context, actual) == Scalar::Unknown || ScalarType(context, expected) == Scalar::Unknown) return false;
    if (context.types[actual].kind == TypeKind::Untyped) {
        auto value = hasValue ? KnownValue(node) : ConstantValue{};
        if (!value.known) return false;
        ApplyConstantType(node, value, expected);
    } else {
        Error(node, "cannot use " + Describe(context, actual) + " as " + Describe(context, expected) + " in call");
    }
    return true;
}

TypeId Analyzer::IndexElement(TypeId type) const {
    auto underlying = context.Underlying(type);
    if (underlying && context.types[underlying].kind == TypeKind::Pointer) {
        const auto element = context.Underlying(context.types[underlying].base);
        if (element && context.types[element].kind == TypeKind::Array) underlying = element;
    }
    if (!underlying) return 0;
    const auto& value = context.types[underlying];
    switch (value.kind) {
        case TypeKind::Array: case TypeKind::Slice: case TypeKind::Map: return value.base;
        case TypeKind::Basic: case TypeKind::Untyped:
            if (value.name == "string" || value.name == "untyped string") return Builtin("byte");
            break;
        default: break;
    }
    return 0;
}

TypeId Analyzer::Brackets(const AstNode& node, ScopeId scope, std::size_t at) {
    const auto& base = *node.children.front();
    const auto& argument = *node.children.back();
    const auto type = Expr(base, scope, at);
    const auto baseRole = context.nodes[base.id].role;
    const auto origin = context.Canonical(type);
    const bool generic = origin && !context.types[origin].typeParameters.empty();
    if (node.kind == K::Instantiation || generic || (baseRole == ReferenceKind::Type && origin)) {
        const auto instance = Instantiate(node, type, argument, scope, at);
        if (baseRole == ReferenceKind::Type && origin && !generic && context.types[origin].kind != TypeKind::External) {
            Error(base, "type " + Describe(context, type) + " does not have type parameters");
        }
        Info(node, scope).role = baseRole == ReferenceKind::Type ? ReferenceKind::Type : ReferenceKind::Instantiation;
        return instance;
    }

    Expr(argument, scope, at);
    const auto element = IndexElement(type);
    if (node.kind == K::Index || element) {
        if (context.nodes[argument.id].role == ReferenceKind::Type) Error(argument, "index must be a value");
        Info(node, scope).role = ReferenceKind::Index;
        Defer(node, "index type, bounds and addressability require type checking");
        return element;
    }
    Defer(node, "index or generic instantiation is unresolved");
    return 0;
}

void Analyzer::LiteralElements(const AstNode& node, TypeId type, ScopeId scope, std::size_t at) {
    auto underlying = context.Underlying(type);
    if (underlying && context.types[underlying].kind == TypeKind::Pointer) {
        underlying = context.Underlying(context.types[underlying].base);
    }
    const bool isStruct = underlying && context.types[underlying].kind == TypeKind::Struct;
    const auto element = underlying && !isStruct ? context.types[underlying].base : 0;
    std::size_t position = 0;
    for (const auto* item : node.children) {
        const AstNode* value = item;
        auto expected = element;
        if (item->kind == K::KeyValue) {
            const auto& key = *item->children.front();
            value = item->children.back();
            if (isStruct && key.kind == K::Identifier) {
                bool complete;
                const auto field = FindMember(type, key.text, true, complete);
                if (field) {
                    expected = context.symbols[field].type;
                    Info(key, scope) = {scope, field, expected, ReferenceKind::Member};
                } else if (complete) {
                    Error(key, "unknown struct field '" + key.text + "'");
                } else {
                    Defer(key, "promoted field lookup is pending");
                }
            } else if (isStruct || !underlying || context.types[underlying].kind == TypeKind::Instance
                       || context.types[underlying].kind == TypeKind::External) {
                Defer(key, "composite key requires a resolved type or a promoted-field lookup");
            } else {
                Expr(key, scope, at);
            }
        } else if (isStruct && position < context.types[underlying].fields.size()) {
            expected = context.symbols[context.types[underlying].fields[position].symbol].type;
        }
        if (value->kind == K::LiteralValue) LiteralElements(*value, expected, scope, at);
        else Expr(*value, scope, at);
        ++position;
    }
}

TypeId Analyzer::Expr(const AstNode& node, ScopeId scope, std::size_t at) {
    const auto found = expressionTypes.find(node.id);
    if (found != expressionTypes.end()) return found->second;
    Info(node, scope);
    TypeId type = 0;
    const auto literal = LiteralKind(node.kind);
    if (literal != ValueKind::Unknown) {
        type = ValueType(literal);
    } else if (ExplicitType(node)) {
        type = ReadType(node, scope, at);
        Info(node, scope).role = ReferenceKind::Type;
    } else {
        switch (node.kind) {
            case K::Identifier: {
                const auto symbol = Reference(node, scope, at);
                if (symbol) {
                    const auto& item = context.symbols[symbol];
                    type = item.type;
                    if (item.scope == universe && item.name == "iota") Error(node, "iota is only defined in constant declarations");
                }
                break;
            }
            case K::Selector:
                type = Selector(node, scope, at);
                break;
            case K::Call: case K::Conversion:
                type = Call(node, scope, at);
                break;
            case K::Index: case K::IndexOrInstantiation: case K::Instantiation:
                type = Brackets(node, scope, at);
                break;
            case K::Parenthesized: {
                const auto& child = *node.children.front();
                type = Expr(child, scope, at);
                const auto info = context.nodes[child.id];
                Info(node, scope) = info;
                break;
            }
            case K::Unary: case K::Receive: {
                const auto& argument = *node.children.front();
                const auto operand = Expr(argument, scope, at);
                if (node.text == "*" && context.nodes[argument.id].role == ReferenceKind::Type) {
                    type = Pointer(operand, &node);
                    Info(node, scope).role = ReferenceKind::Type;
                    break;
                }
                const auto underlying = context.Underlying(operand);
                if (node.text == "&") type = Pointer(DefaultType(operand), &node);
                else if (node.text == "*" || node.kind == K::Receive) {
                    const auto kind = node.kind == K::Receive ? TypeKind::Channel : TypeKind::Pointer;
                    if (underlying && context.types[underlying].kind == kind) type = context.types[underlying].base;
                } else type = operand;
                Defer(node, "unary operand type and addressability checks are pending");
                break;
            }
            case K::Binary: {
                const auto left = Expr(*node.children.front(), scope, at);
                const auto right = Expr(*node.children.back(), scope, at);
                const bool leftUntyped = left && context.types[left].kind == TypeKind::Untyped;
                const bool rightUntyped = right && context.types[right].kind == TypeKind::Untyped;
                if (Comparison(node.text)) type = Builtin("untyped bool");
                else if (node.text == "<<" || node.text == ">>") type = left;
                else if (left && right) {
                    if (context.Canonical(left) == context.Canonical(right)) type = left;
                    else if (leftUntyped && !rightUntyped) type = right;
                    else if (!leftUntyped && rightUntyped) type = left;
                    else if (leftUntyped && rightUntyped) {
                        for (auto kind : {ValueKind::Complex, ValueKind::Float, ValueKind::Rune, ValueKind::Integer}) {
                            if (left == ValueType(kind) || right == ValueType(kind)) { type = ValueType(kind); break; }
                        }
                    }
                }
                const auto leftKind = ScalarType(context, left);
                const auto rightKind = ScalarType(context, right);
                const bool shift = node.text == "<<" || node.text == ">>";
                const auto comparisonKind = leftUntyped && rightUntyped ? std::max(leftKind, rightKind)
                    : leftUntyped ? rightKind : leftKind;
                const auto resultKind = Comparison(node.text) ? comparisonKind : ScalarType(context, type);
                if (leftKind == Scalar::Unknown || rightKind == Scalar::Unknown || shift) {
                    Defer(node, "binary operand compatibility is pending");
                } else if (context.nodes[node.children.front()->id].role == ReferenceKind::Type
                           || context.nodes[node.children.back()->id].role == ReferenceKind::Type) {
                    Error(node, "binary operator requires value operands");
                } else if (!leftUntyped && !rightUntyped && context.Canonical(left) != context.Canonical(right)) {
                    Error(node, "mismatched operand types for '" + node.text + "'");
                } else if (!SupportsBinary(resultKind, node.text)
                           || ((leftKind == Scalar::Boolean || leftKind == Scalar::String
                                || rightKind == Scalar::Boolean || rightKind == Scalar::String) && leftKind != rightKind)) {
                    Error(node, "invalid operands for '" + node.text + "'");
                } else {
                    const bool division = node.text == "/" || node.text == "%";
                    auto divisor = division ? KnownValue(*node.children.back()) : ConstantValue{};
                    if (leftUntyped != rightUntyped) {
                        const auto& operand = *(leftUntyped ? node.children.front() : node.children.back());
                        auto value = rightUntyped && division ? divisor : KnownValue(operand);
                        if (value.known) ApplyConstantType(operand, value, leftUntyped ? right : left);
                        else Defer(node, "binary operand representability is pending");
                        if (rightUntyped) divisor = std::move(value);
                    }
                    if (division && ZeroConstant(divisor)) {
                        Error(*node.children.back(), "division by zero");
                    }
                }
                break;
            }
            case K::TypeAssertion:
                Expr(*node.children.front(), scope, at);
                type = ReadType(*node.children.back(), scope, at);
                Defer(node, "type assertion compatibility is pending");
                break;
            case K::Slice: case K::FullSlice: {
                const auto base = Expr(*node.children.front(), scope, at);
                for (std::size_t i = 1; i < node.children.size(); ++i) Expr(*node.children[i], scope, at);
                auto underlying = context.Underlying(base);
                if (underlying && context.types[underlying].kind == TypeKind::Pointer) {
                    underlying = context.Underlying(context.types[underlying].base);
                }
                if (underlying && context.types[underlying].kind == TypeKind::Array) {
                    type = NewType(TypeKind::Slice, &node);
                    context.types[type].base = context.types[underlying].base;
                } else if (underlying && (context.types[underlying].kind == TypeKind::Slice
                           || context.types[underlying].name == "string"
                           || context.types[underlying].name == "untyped string")) type = base;
                Defer(node, "slice bounds and addressability are pending");
                break;
            }
            case K::CompositeLiteral:
                type = ReadType(*node.children.front(), scope, at);
                LiteralElements(*node.children.back(), type, scope, at);
                Defer(node, "composite literal keys, values and assignability require type checking");
                break;
            case K::FunctionLiteral: {
                const auto id = RegisterFunction(node, scope);
                type = context.functions[id].signature;
                Visit(*node.children.back(), context.functions[id].scope, true);
                break;
            }
            default:
                for (const auto* child : node.children) Expr(*child, scope, at);
                break;
        }
    }
    Info(node, scope).type = type;
    expressionTypes.emplace(node.id, type);
    return type;
}

std::vector<TypeId> Analyzer::ValueTypes(const AstNode& node, ScopeId scope, std::size_t at,
                                         std::size_t arity) {
    if (node.kind == K::Values) {
        if (node.children.size() == 1) return ValueTypes(*node.children.front(), scope, at, arity);
        std::vector<TypeId> types;
        for (const auto* child : node.children) {
            auto values = ValueTypes(*child, scope, at, 1);
            types.push_back(values.empty() ? 0 : values.front());
        }
        if (types.size() != arity) Error(node, "assignment has a different number of values and names");
        return types;
    }

    const auto type = Expr(node, scope, at);
    const auto& expression = Unparen(node);
    if (context.nodes[node.id].role == ReferenceKind::Type
        || (expression.kind == K::Identifier && expression.text == "_")) {
        Error(node, "expected a value");
    }
    if (expression.kind == K::Call && context.nodes[expression.id].role != ReferenceKind::Conversion) {
        const auto& callee = *expression.children.front();
        const auto signature = context.Underlying(context.nodes[callee.id].type);
        if (signature && context.types[signature].kind == TypeKind::Function
            && context.types[signature].typeParameters.empty()) {
            std::vector<TypeId> types;
            for (const auto& result : context.types[signature].results) types.push_back(result.type);
            if (types.size() != arity) Error(node, "call returns a different number of values");
            return types;
        }
        Defer(node, "number and types of call results are unresolved");
        return {type};
    }
    if (arity == 2 && (expression.kind == K::TypeAssertion || expression.kind == K::Receive)) {
        return {type, Builtin("untyped bool")};
    }
    if (arity == 2 && context.nodes[expression.id].role == ReferenceKind::Index) {
        const auto base = context.Underlying(context.nodes[expression.children.front()->id].type);
        if (base && context.types[base].kind == TypeKind::Map) return {type, Builtin("untyped bool")};
    }
    if (arity != 1) {
        if (type) Error(node, "one value cannot initialize " + std::to_string(arity) + " targets");
        else Defer(node, "number of values is unresolved");
    }
    return {type};
}

ConstantValue Analyzer::Evaluate(const AstNode& node, const Declaration& job) {
    const auto scope = job.scope;
    Info(node, scope);
    ConstantValue value;
    TypeId type = 0;
    if (LiteralKind(node.kind) != ValueKind::Unknown) {
        value = Literal(node);
    } else if (node.kind == K::Identifier) {
        const auto symbol = Reference(node, scope, job.at);
        if (symbol) {
            const auto& item = context.symbols[symbol];
            type = item.type;
            if (item.kind != SymbolKind::Constant) {
                Error(node, "'" + item.name + "' is not a constant");
            } else if (item.scope == universe) {
                if (item.name == "true" || item.name == "false") value = {ValueKind::Boolean, item.name, true};
                else if (job.iota) value = {ValueKind::Integer, std::to_string(*job.iota), true};
                else Error(node, "iota is only defined in constant declarations");
            } else {
                value = context.constants[constants.at(symbol)].value;
            }
        }
    } else if (node.kind == K::Parenthesized || node.kind == K::Unary) {
        const auto& operand = *node.children.front();
        const auto nested = Evaluate(operand, job);
        value = node.kind == K::Parenthesized ? nested : ConstantUnary(node.text, nested);
        type = context.nodes[operand.id].type;
    } else if (node.kind == K::Binary) {
        const auto& lhs = *node.children.front();
        const auto& rhs = *node.children.back();
        auto left = Evaluate(lhs, job);
        auto right = Evaluate(rhs, job);
        const auto leftType = context.nodes[lhs.id].type;
        const auto rightType = context.nodes[rhs.id].type;
        const bool leftTyped = leftType && context.types[leftType].kind != TypeKind::Untyped;
        const bool rightTyped = rightType && context.types[rightType].kind != TypeKind::Untyped;
        const bool shift = node.text == "<<" || node.text == ">>";
        const auto leftKind = ScalarType(context, leftType);
        const auto rightKind = ScalarType(context, rightType);
        const auto operandKind = leftTyped ? leftKind : rightTyped ? rightKind : std::max(leftKind, rightKind);
        if (leftTyped && rightTyped && !shift && context.Canonical(leftType) != context.Canonical(rightType)) {
            Error(node, "constant operands have distinct types");
        } else if (!shift && left.known && right.known
                   && (!SupportsBinary(operandKind, node.text)
                       || ((leftKind == Scalar::Boolean || leftKind == Scalar::String
                            || rightKind == Scalar::Boolean || rightKind == Scalar::String) && leftKind != rightKind))) {
            Error(node, "invalid constant operands for '" + node.text + "'");
        } else {
            if (!shift && leftTyped && !rightTyped) ApplyConstantType(rhs, right, leftType);
            if (!shift && rightTyped && !leftTyped) ApplyConstantType(lhs, left, rightType);
            if ((node.text == "/" || node.text == "%") && ZeroConstant(right)) {
                Error(rhs, "division by zero in constant expression");
            } else {
                value = ConstantBinary(node.text, left, right);
            }
            if (Comparison(node.text)) type = Builtin("untyped bool");
            else if (shift) type = leftType;
            else if (leftTyped) type = leftType;
            else if (rightTyped) type = rightType;
            if (!value.known) {
                if (Comparison(node.text)) value.kind = ValueKind::Boolean;
                else if (left.kind == right.kind) value.kind = left.kind;
                else if (Numeric(left.kind) && Numeric(right.kind)) value.kind = std::max(left.kind, right.kind);
            }
        }
    } else if (node.kind == K::Call && node.children.front()->kind == K::Identifier
               && node.children.front()->text == "len" && node.children.back()->children.size() == 1
               && context.Lookup(scope, "len", job.at) == context.FindLocal(universe, "len")) {
        Reference(*node.children.front(), scope, job.at);
        const auto& argument = *node.children.back()->children.front();
        std::vector<const AstNode*> pending{&argument};
        bool constantOperand = true;
        while (!pending.empty()) {
            const auto& part = Unparen(*pending.back());
            pending.pop_back();
            if (part.kind == K::Identifier) {
                const auto symbol = context.Lookup(scope, part.text, job.at);
                constantOperand = symbol && context.symbols[symbol].kind == SymbolKind::Constant;
            } else if (part.kind == K::Binary && part.text == "+") {
                pending.insert(pending.end(), part.children.begin(), part.children.end());
            } else {
                constantOperand = LiteralKind(part.kind) == ValueKind::String;
            }
            if (!constantOperand) break;
        }
        if (constantOperand) {
            const auto string = Evaluate(argument, job);
            if (string.known && string.kind == ValueKind::String) {
                value = {ValueKind::Integer, std::to_string(string.value.size()), true};
            }
        } else {
            // An array variable may be a valid operand of a constant len expression.
            Expr(argument, scope, job.at);
        }
        type = Builtin("int");
    } else if (const auto target = ConstantConversion(node, scope, job.at)) {
        Expr(*node.children.front(), scope, job.at);
        type = target;
        Info(node, scope).role = ReferenceKind::Conversion;
        value = Evaluate(*node.children.back()->children.front(), job);
    } else {
        type = Expr(node, scope, job.at);
    }
    if (!type) type = ValueType(value.kind);
    ApplyConstantType(node, value, type);
    Info(node, scope).type = type;
    return value;
}

TypeId Analyzer::ConstantConversion(const AstNode& node, ScopeId scope, std::size_t at) const {
    if (node.kind != K::Call) return 0;
    const auto& arguments = node.children.back()->children;
    if (arguments.size() != 1 || arguments.front()->kind == K::Spread) return 0;
    const auto& name = Unparen(*node.children.front());
    if (name.kind != K::Identifier) return 0;
    const auto symbol = context.Lookup(scope, name.text, at);
    if (!symbol || context.symbols[symbol].kind != SymbolKind::Type) return 0;
    const auto type = context.symbols[symbol].type;
    const auto scalar = ScalarType(context, type);
    return scalar == Scalar::Integer || scalar == Scalar::Float || scalar == Scalar::Complex ? type : 0;
}

ConstantValue Analyzer::KnownValue(const AstNode& node) const {
    const auto& expression = Unparen(node);
    if (LiteralKind(expression.kind) != ValueKind::Unknown) return Literal(expression);
    if (expression.kind == K::Identifier && expression.id < context.nodes.size()) {
        const auto id = context.nodes[expression.id].symbol;
        const auto entry = constants.find(id);
        if (entry != constants.end()) return context.constants[entry->second].value;
        if (id && context.symbols[id].scope == universe && context.symbols[id].kind == SymbolKind::Constant) {
            const auto& name = context.symbols[id].name;
            if (name == "true" || name == "false") return {ValueKind::Boolean, name, true};
        }
    }
    if (expression.kind == K::Unary) {
        return ConstantUnary(expression.text, KnownValue(*expression.children.front()));
    }
    if (expression.kind == K::Binary && expression.id < context.nodes.size()) {
        const auto type = context.nodes[expression.id].type;
        const auto leftType = context.nodes[expression.children.front()->id].type;
        const auto rightType = context.nodes[expression.children.back()->id].type;
        if (type && leftType && rightType && context.types[leftType].kind == TypeKind::Untyped
            && context.types[rightType].kind == TypeKind::Untyped) {
            return ConstantBinary(expression.text, KnownValue(*expression.children.front()),
                                  KnownValue(*expression.children.back()));
        }
    }
    return {};
}
