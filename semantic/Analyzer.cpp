#include "Analyzer.h"

#include <algorithm>
#include <utility>

using namespace Semantic;

const AstNode* Semantic::Child(const AstNode& node, K kind) {
    const auto found = std::find_if(node.children.begin(), node.children.end(),
                                   [kind](const AstNode* child) { return child->kind == kind; });
    return found == node.children.end() ? nullptr : *found;
}

const AstNode& Semantic::Unparen(const AstNode& node) {
    const AstNode* result = &node;
    while (result->kind == K::Parenthesized) result = result->children.front();
    return *result;
}

bool Semantic::ExplicitType(const AstNode& node) {
    switch (Unparen(node).kind) {
        case K::NamedType: case K::PointerType: case K::ArrayType: case K::InferredArrayType:
        case K::SliceType: case K::MapType: case K::StructType: case K::InterfaceType:
        case K::FunctionType: case K::ChannelType: return true;
        default: return false;
    }
}

Context Semantic::Analyze(const AstNode& root, std::string filename) {
    return Analyzer{}.Run(root, std::move(filename));
}

Site Analyzer::At(const AstNode& node) const {
    return {1, node.id, node.range};
}

NodeInfo& Analyzer::Info(const AstNode& node, ScopeId scope) {
    if (context.nodes.size() <= node.id) context.nodes.resize(node.id + 1);
    auto& info = context.nodes[node.id];
    info.scope = scope;
    return info;
}

void Analyzer::Report(Severity severity, const AstNode& node, std::string message) {
    if (reported.emplace(node.id, message).second) {
        context.diagnostics.push_back({severity, At(node), std::move(message)});
    }
}

void Analyzer::Error(const AstNode& node, std::string message) {
    Report(Severity::Error, node, std::move(message));
}

void Analyzer::Defer(const AstNode& node, std::string message) {
    Report(Severity::Deferred, node, std::move(message));
}

void Analyzer::ApplyConstantType(const AstNode& node, ConstantValue& value, TypeId type) {
    const auto underlying = context.Underlying(type);
    if (!value.known || !underlying || context.types[underlying].kind != TypeKind::Basic) return;
    const auto& target = context.types[underlying].name;
    if (target == "string" && value.kind == ValueKind::String) return;
    if (target == "bool" && value.kind == ValueKind::Boolean) return;
    if (target != "string" && target != "bool") {
        if (IsFloatingType(target)) {
            if (value.kind != ValueKind::Boolean && value.kind != ValueKind::String) {
                if (auto rounded = RoundNumeric(value, target)) {
                    value = std::move(*rounded);
                    return;
                }
            }
        } else if (const auto integer = IntegralValue(value)) {
            const bool platformWidth = target == "int" || target == "uint" || target == "uintptr";
            const bool signedInteger = target == "int";
            const auto largest = platformWidth ? (signedInteger ? "int64" : "uint64") : target;
            if (FitsInteger(*integer, largest)) {
                if (platformWidth && !FitsInteger(*integer, signedInteger ? "int32" : "uint32")) {
                    Defer(node, "integer representability depends on target width");
                }
                value = {value.kind == ValueKind::Rune ? ValueKind::Rune : ValueKind::Integer, *integer, true};
                return;
            }
        }
    }
    Error(node, "constant " + value.value + " is not representable as " + Describe(context, type));
    value.known = false;
}

SymbolId Analyzer::Declare(const AstNode& node, ScopeId scope, SymbolKind kind, TypeId type,
                           std::size_t visibleFrom, bool bind) {
    if (scope == package && node.text == "init" && kind != SymbolKind::Function) {
        Error(node, "init may only name a package initialization function");
    }
    const SymbolId id = context.Declare({node.text, kind, scope, At(node), type, visibleFrom, {}, false}, bind);
    if (!id) Error(node, "redeclaration of '" + node.text + "' in the same scope");
    else if (kind == SymbolKind::Variable && context.scopes[scope].function && node.text != "_") {
        localVariables.emplace(id, &node);
    }
    Info(node, scope) = {scope, id, type, ReferenceKind::Declaration};
    return id;
}

SymbolId Analyzer::Reference(const AstNode& node, ScopeId scope, std::size_t at, bool qualifier, bool read) {
    if (node.text == "_") {
        Info(node, scope).role = ReferenceKind::Blank;
        return 0;
    }
    SymbolId id = context.Lookup(scope, node.text, at);
    if (!id && qualifier && implicitImport) {
        for (const auto candidate : context.scopes[file].symbols) {
            const auto& item = context.symbols[candidate];
            if (!item.provisional || item.name != node.text) continue;
            if (id) {
                id = 0;
                break;
            }
            id = candidate;
        }
        if (id) Defer(node, "package qualifier uses a provisional import name");
    }
    if (!id) {
        if (dotImport || (qualifier && implicitImport)) {
            Defer(node, "name '" + node.text + "' requires import resolution");
        } else {
            Error(node, "undefined identifier '" + node.text + "'");
        }
        Info(node, scope).role = ReferenceKind::Unresolved;
        return 0;
    }
    const auto kind = context.symbols[id].kind;
    if (kind == SymbolKind::Variable || kind == SymbolKind::Constant) Resolve(id);
    if (read && kind == SymbolKind::Variable) readVariables.insert(id);
    const auto role = kind == SymbolKind::Type || kind == SymbolKind::TypeParameter
        ? ReferenceKind::Type : ReferenceKind::Value;
    Info(node, scope) = {scope, id, context.symbols[id].type, role};
    return id;
}

TypeId Analyzer::Builtin(std::string_view name) const {
    return builtinTypes.at(std::string(name));
}

TypeId Analyzer::NewType(TypeKind kind, const AstNode* node, std::string name) {
    Type type{};
    type.kind = kind;
    type.name = std::move(name);
    if (node) type.declaration = At(*node);
    return context.AddType(std::move(type));
}

void Analyzer::AddUniverse() {
    universe = context.AddScope(ScopeKind::Universe, 0);
    for (const auto* name : {"bool", "string", "int", "int8", "int16", "int32", "int64",
                             "uint", "uint8", "uint16", "uint32", "uint64", "uintptr",
                             "float32", "float64", "complex64", "complex128"}) {
        const TypeId type = NewType(TypeKind::Basic, nullptr, name);
        builtinTypes.emplace(name, type);
        context.Declare({name, SymbolKind::Type, universe, {}, type, 0, {}, false});
    }
    for (const auto* name : {"any", "error", "comparable"}) {
        const TypeId type = NewType(TypeKind::Interface, nullptr, name);
        builtinTypes.emplace(name, type);
        context.Declare({name, SymbolKind::Type, universe, {}, type, 0, {}, false});
    }
    for (const auto& [alias, target] : {std::pair{"byte", "uint8"}, std::pair{"rune", "int32"}}) {
        const TypeId type = NewType(TypeKind::Alias, nullptr, alias);
        context.types[type].base = Builtin(target);
        builtinTypes.emplace(alias, type);
        context.Declare({alias, SymbolKind::Type, universe, {}, type, 0, {}, false});
    }
    for (const auto* name : {"untyped int", "untyped rune", "untyped float", "untyped complex",
                             "untyped string", "untyped bool", "untyped nil"}) {
        builtinTypes.emplace(name, NewType(TypeKind::Untyped, nullptr, name));
    }
    for (const auto* name : {"true", "false", "iota"}) {
        context.Declare({name, SymbolKind::Constant, universe, {},
                         Builtin(std::string_view(name) == "iota" ? "untyped int" : "untyped bool"), 0, {}, false});
    }
    context.Declare({"nil", SymbolKind::Builtin, universe, {}, Builtin("untyped nil"), 0, {}, false});
    for (const auto* name : {"append", "cap", "clear", "close", "complex", "copy", "delete", "imag",
                             "len", "make", "max", "min", "new", "panic", "print", "println", "real", "recover"}) {
        context.Declare({name, SymbolKind::Builtin, universe, {}, 0, 0, {}, false});
    }
}

void Analyzer::Imports(const AstNode& group) {
    for (const auto* spec : group.children) {
        const AstNode& literal = *spec->children.back();
        const std::string path = DecodeString(literal).value_or(literal.text);
        const AstNode* name = spec->children.size() == 2 ? spec->children.front() : nullptr;
        const bool dot = spec->kind == K::DotImport;
        const bool provisional = !dot && !name;
        std::string alias = dot ? "." : name ? name->text : path.substr(path.find_last_of('/') + 1);
        // Version suffixes commonly occur in import paths. Only a package loader can confirm the name.
        const auto lastSlash = path.find_last_of('/');
        if (provisional && lastSlash != std::string::npos && alias.size() > 1 && alias.front() == 'v'
            && alias.find_first_not_of("0123456789", 1) == std::string::npos) {
            const auto parent = path.substr(0, lastSlash);
            alias = parent.substr(parent.find_last_of('/') + 1);
        }
        dotImport = dotImport || dot;
        implicitImport = implicitImport || provisional;
        if (name && name->text != "_" && context.FindLocal(package, name->text)) {
            Error(*name, "import '" + name->text + "' conflicts with a package declaration");
        }
        const AstNode& site = name ? *name : *spec;
        const bool bind = !dot && !provisional;
        const auto id = context.Declare({alias, SymbolKind::Import, file, At(site), 0, 0, path, provisional}, bind);
        if (!id) Error(site, "redeclaration of import '" + alias + "'");
        else Info(site, file) = {file, id, 0, ReferenceKind::Declaration};
        if (provisional) Defer(*spec, "default import name requires reading package '" + path + "'");
        if (dot) Defer(*spec, "dot import requires the exported names of '" + path + "'");
        if (name && name->text != "_") Defer(*spec, "imported package and unused-import checks are pending");
    }
}

void Analyzer::CollectPackage(const AstNode& root) {
    for (const auto* node : root.children) {
        switch (node->kind) {
            case K::VarDeclaration: case K::ConstDeclaration: case K::TypeDeclaration:
                RegisterGroup(*node, package, file, true);
                break;
            case K::Function: {
                const auto& name = *node->children.front();
                Declare(name, package, SymbolKind::Function, 0, 0, name.text != "init");
                break;
            }
            default: break;
        }
    }
    for (const auto* node : root.children) if (node->kind == K::Import) Imports(*node);
}

void Analyzer::RegisterGroup(const AstNode& group, ScopeId target, ScopeId lookup, bool global) {
    Info(group, lookup);
    const bool constant = group.kind == K::ConstDeclaration;
    const AstNode* inheritedType = nullptr;
    const AstNode* inheritedValues = nullptr;
    std::size_t index = 0;
    for (const auto* spec : group.children) {
        Info(*spec, lookup);
        const auto& names = *spec->children.front();
        if (group.kind == K::TypeDeclaration) {
            const TypeId type = NewType(spec->kind == K::TypeAlias ? TypeKind::Alias : TypeKind::Named, spec, names.text);
            const SymbolId id = Declare(names, target, SymbolKind::Type, type, global ? 0 : names.range.begin);
            if (id) {
                declarations.emplace(id, Declaration{spec, lookup, spec->children.back(), nullptr, {}, names.range.begin});
                if (!global) Resolve(id);
            }
            continue;
        }

        const AstNode* type = spec->children.size() > 1 && spec->children[1]->kind != K::Values ? spec->children[1] : nullptr;
        const AstNode* values = Child(*spec, K::Values);
        if (constant) {
            if (values) {
                inheritedType = type;
                inheritedValues = values;
            } else {
                type = inheritedType;
                values = inheritedValues;
            }
            if (values && values->children.size() != names.children.size()) {
                Error(*spec, "constant declaration requires one expression per name");
            }
        } else if (values && values->children.size() != 1 && values->children.size() != names.children.size()) {
            Error(*spec, "variable declaration has a different number of expressions and names");
        }

        std::vector<SymbolId> ids;
        for (std::size_t i = 0; i < names.children.size(); ++i) {
            const AstNode& name = *names.children[i];
            const auto kind = constant ? SymbolKind::Constant : SymbolKind::Variable;
            const auto id = Declare(name, target, kind, 0, global ? 0 : spec->range.end);
            if (!id) continue;
            const AstNode* value = nullptr;
            if (values && i < values->children.size()) value = values->children[i];
            if (!constant && values && values->children.size() == 1) value = values->children.front();
            Declaration job{spec, lookup, type, value, constant ? std::optional<std::size_t>{index} : std::nullopt,
                            spec->range.begin};
            job.valueIndex = values && values->children.size() == 1 && !constant ? i : 0;
            job.arity = values && values->children.size() == 1 && !constant ? names.children.size() : 1;
            declarations.emplace(id, job);
            if (constant) {
                constants.emplace(id, context.constants.size());
                context.constants.push_back({id, At(*spec), value ? At(*value) : Site{}, {}});
            }
            ids.push_back(id);
        }
        if (!global) for (const auto id : ids) Resolve(id);
        ++index;
    }
}

void Analyzer::Resolve(SymbolId id) {
    const auto found = declarations.find(id);
    if (found == declarations.end()) return;
    auto& job = found->second;
    if (job.state == Declaration::State::Done) return;
    if (job.state == Declaration::State::Resolving) {
        Error(*job.definition, "initialization cycle involving '" + context.symbols[id].name + "'");
        return;
    }
    job.state = Declaration::State::Resolving;
    const SymbolKind kind = context.symbols[id].kind;
    TypeId type = context.symbols[id].type;
    if (kind == SymbolKind::Type) {
        ScopeId lookup = job.scope;
        if (const auto* list = Child(*job.definition, K::TypeParameters)) {
            lookup = context.AddScope(ScopeKind::TypeParameters, lookup, At(*list));
            auto parameters = TypeParameters(list, lookup);
            context.types[type].typeParameters = std::move(parameters);
            Defer(*list, "type parameter constraints and substitutions require type checking");
        }
        const TypeId base = ReadType(*job.type, lookup, job.at);
        context.types[type].base = base;
    } else {
        if (job.type) type = ReadType(*job.type, job.scope, job.at);
        if (kind == SymbolKind::Constant && job.value) {
            auto value = Evaluate(*job.value, job);
            auto& entry = context.constants[constants.at(id)];
            const TypeId expressionType = context.nodes[job.value->id].type;
            const bool typed = expressionType && context.types[expressionType].kind != TypeKind::Untyped;
            if (!type) {
                type = typed ? expressionType : ValueType(value.kind);
            }
            const TypeId underlying = context.Underlying(type);
            if (!value.known) Defer(*job.definition, "constant value was not evaluated");
            if (job.type && underlying && context.types[underlying].kind != TypeKind::Basic
                && context.types[underlying].kind != TypeKind::External) {
                Error(*job.definition, "invalid constant type " + Describe(context, type));
                value.known = false;
            } else if (job.type && underlying && context.types[underlying].kind == TypeKind::Basic
                       && typed && context.Canonical(expressionType) != context.Canonical(type)) {
                Error(*job.value, "cannot assign " + Describe(context, expressionType) + " to " + Describe(context, type));
                value.known = false;
            } else if (job.type) {
                ApplyConstantType(*job.value, value, type);
            }
            entry.value = std::move(value);
        } else if (job.value) {
            const auto values = ValueTypes(*job.value, job.scope, job.at, job.arity);
            const TypeId source = job.valueIndex < values.size() ? values[job.valueIndex] : 0;
            const TypeId underlying = context.Underlying(type);
            auto value = job.arity == 1 ? KnownValue(*job.value) : ConstantValue{};
            const bool untyped = source && context.types[source].kind == TypeKind::Untyped;
            if (!type) type = DefaultType(source);
            else if (untyped && value.known && underlying && context.types[underlying].kind == TypeKind::Basic) {
                ApplyConstantType(*job.value, value, type);
            } else if (!source || context.Canonical(type) != context.Canonical(source)) {
                Defer(*job.definition, "initializer assignability requires type checking");
            }
            if (!type) Defer(*job.definition, "variable type could not be inferred");
            if (!job.type && untyped) {
                if (value.known) ApplyConstantType(*job.value, value, type);
                else if (value.kind == ValueKind::Float || value.kind == ValueKind::Complex) {
                    Defer(*job.value, "floating-point and complex representability are pending");
                }
            }
        }
    }
    context.symbols[id].type = type;
    const auto site = context.symbols[id].declaration.node;
    if (site && context.nodes[site].symbol == id) context.nodes[site].type = type;
    job.state = Declaration::State::Done;
}

void Analyzer::BindShort(const AstNode& node, ScopeId scope, const std::vector<TypeId>& types) {
    const auto* targets = Child(node, K::Targets);
    if (!targets) return;
    std::set<std::string> names;
    bool introduced = false;
    const auto* values = node.kind == K::ShortDeclaration ? Child(node, K::Values) : nullptr;
    for (std::size_t i = 0; i < targets->children.size(); ++i) {
        const AstNode& name = *targets->children[i];
        if (name.text == "_") {
            Info(name, scope).role = ReferenceKind::Blank;
            continue;
        }
        if (!names.insert(name.text).second) {
            Error(name, "name '" + name.text + "' occurs more than once on the left of :=");
            continue;
        }
        const TypeId source = i < types.size() ? types[i] : 0;
        const TypeId type = DefaultType(source);
        const SymbolId existing = context.FindLocal(scope, name.text);
        const AstNode* initializer = values && i < values->children.size() ? values->children[i] : nullptr;
        auto value = initializer ? KnownValue(*initializer) : ConstantValue{};
        const auto target = existing ? context.symbols[existing].type : type;
        const auto underlying = context.Underlying(target);
        const bool knownBasicConstant = value.known && source && context.types[source].kind == TypeKind::Untyped
            && underlying && context.types[underlying].kind == TypeKind::Basic;
        if (knownBasicConstant) ApplyConstantType(*initializer, value, target);
        if (!existing) {
            introduced = Declare(name, scope, SymbolKind::Variable, type, node.range.end) != 0 || introduced;
            if (!type) Defer(name, "short declaration type could not be inferred");
            continue;
        }
        const auto& symbol = context.symbols[existing];
        Info(name, scope) = {scope, existing, symbol.type, ReferenceKind::Value};
        if (symbol.kind != SymbolKind::Variable && symbol.kind != SymbolKind::Parameter
            && symbol.kind != SymbolKind::Result && symbol.kind != SymbolKind::Receiver) {
            Error(name, "short declaration cannot redeclare '" + name.text + "' as a variable");
        } else if (!knownBasicConstant && (!type || context.Canonical(symbol.type) != context.Canonical(type))) {
            Defer(name, "short redeclaration requires an assignability check");
        }
    }
    if (!introduced) Error(node, "no new variables on left side of :=");
}

void Analyzer::VisitCases(const AstNode& node, ScopeId scope) {
    const auto* guard = Child(node, K::TypeSwitchGuard);
    TypeId guardedType = 0;
    const AstNode* guardName = nullptr;
    if (guard) {
        guardedType = Expr(*guard->children.back(), scope, guard->range.begin);
        if (const auto* targets = Child(*guard, K::Targets)) guardName = targets->children.front();
        Defer(*guard, "type switch cases require interface and type compatibility checks");
    }
    std::vector<SymbolId> guardVariables;
    for (const auto* clause : Child(node, K::Cases)->children) {
        const ScopeId block = context.AddScope(ScopeKind::Case, scope, At(*clause));
        Info(*clause, block);
        TypeId variableType = guardedType;
        const auto& first = *clause->children.front();
        if (first.kind == K::CaseTypes) {
            for (const auto* type : first.children) {
                const auto& candidate = Unparen(*type);
                const auto* name = Child(candidate, K::Identifier);
                if (name && name->text == "nil" && context.Lookup(scope, "nil", type->range.begin) == context.FindLocal(universe, "nil")) {
                    Reference(*name, scope, type->range.begin);
                } else {
                    const TypeId resolved = ReadType(*type, scope, type->range.begin);
                    if (first.children.size() == 1) variableType = resolved;
                }
            }
        } else if (first.kind != K::CaseBody) {
            Visit(first, node.kind == K::Select ? block : scope);
        }
        const auto& body = *clause->children.back();
        if (guardName && guardName->text != "_") {
            // One guard node introduces a different variable in each clause.
            const auto id = context.Declare({guardName->text, SymbolKind::Variable, block, At(*guardName),
                                             variableType, body.range.begin, {}, false});
            if (!id) Error(*guardName, "duplicate type switch variable");
            else guardVariables.push_back(id);
        }
        Visit(body, block, true);
    }
    if (guardName && guardName->text != "_") {
        typeSwitchVariables.emplace_back(guardName, std::move(guardVariables));
    }
}

void Analyzer::VisitAssignmentTarget(const AstNode& node, ScopeId scope) {
    const auto& target = Unparen(node);
    if (target.kind != K::Identifier) {
        Expr(node, scope, node.range.begin);
        return;
    }
    Reference(target, scope, target.range.begin, false, false);
    if (&target != &node) {
        const auto info = context.nodes[target.id];
        Info(node, scope) = info;
    }
}

void Analyzer::CheckUnusedVariables() {
    for (const auto& [symbol, name] : localVariables) {
        if (!readVariables.count(symbol)) Error(*name, "declared and not used: " + name->text);
    }
    for (const auto& [name, symbols] : typeSwitchVariables) {
        if (std::none_of(symbols.begin(), symbols.end(), [&](SymbolId id) { return readVariables.count(id); })) {
            Error(*name, "declared and not used: " + name->text);
        }
    }
}

void Analyzer::Visit(const AstNode& node, ScopeId scope, bool reuseBlock) {
    Info(node, scope);
    switch (node.kind) {
        case K::VarDeclaration: case K::ConstDeclaration: case K::TypeDeclaration:
            RegisterGroup(node, scope, scope, false);
            return;
        case K::Block: case K::CaseBody:
            if (!reuseBlock) {
                scope = context.AddScope(ScopeKind::Block, scope, At(node));
                Info(node, scope);
            }
            break;
        case K::If: case K::For:
            scope = context.AddScope(node.kind == K::If ? ScopeKind::If : ScopeKind::For, scope, At(node));
            Info(node, scope);
            break;
        case K::Switch: case K::TypeSwitch: case K::Select:
            if (node.kind != K::Select) scope = context.AddScope(ScopeKind::Switch, scope, At(node));
            Info(node, scope);
            for (const auto* child : node.children) {
                if (child->kind == K::Condition) {
                    // This wrapper also holds the tag of an expression switch.
                    Info(*child, scope);
                    Visit(*child->children.front(), scope);
                    Defer(*child, "switch tag and case compatibility require type checking");
                } else if (child->kind != K::TypeSwitchGuard && child->kind != K::Cases) {
                    Visit(*child, scope);
                }
            }
            VisitCases(node, scope);
            return;
        case K::ShortDeclaration: {
            const auto& targets = *node.children.front();
            const auto values = ValueTypes(*node.children.back(), scope, node.range.begin, targets.children.size());
            BindShort(node, scope, values);
            return;
        }
        case K::Range: {
            const auto& iterable = *node.children.back();
            const TypeId type = Expr(iterable, scope, iterable.range.begin);
            TypeId underlying = context.Underlying(type);
            if (underlying && context.types[underlying].kind == TypeKind::Pointer) {
                underlying = context.Underlying(context.types[underlying].base);
            }
            std::vector<TypeId> types;
            if (underlying) {
                const auto& value = context.types[underlying];
                switch (value.kind) {
                    case TypeKind::Array: case TypeKind::Slice: types = {Builtin("int"), value.base}; break;
                    case TypeKind::Map: types = {value.key, value.base}; break;
                    case TypeKind::Channel: types = {value.base}; break;
                    case TypeKind::Untyped: case TypeKind::Basic:
                        if (value.name == "string" || value.name == "untyped string") types = {Builtin("int"), Builtin("rune")};
                        else if (value.name == "untyped int" || value.name == "untyped rune"
                                 || value.name.compare(0, 3, "int") == 0 || value.name.compare(0, 4, "uint") == 0) {
                            types = {DefaultType(type)};
                        }
                        break;
                    default: break;
                }
            }
            if (node.text == ":=") BindShort(node, scope, types);
            else if (const auto* targets = Child(node, K::Targets)) {
                for (const auto* target : targets->children) VisitAssignmentTarget(*target, scope);
            }
            Defer(node, "range operand and assignment compatibility require type checking");
            return;
        }
        case K::Label: case K::Goto: case K::Break: case K::Continue:
            if (!node.children.empty()) Defer(node, "label resolution and jump validation are pending");
            if (node.kind == K::Label && node.children.size() == 2) Visit(*node.children.back(), scope);
            return;
        case K::Return:
            if (!node.children.empty()) Defer(node, "return values require type checking");
            break;
        case K::Assignment: {
            const auto& targets = *node.children.front();
            for (const auto* target : targets.children) {
                if (node.text == "=") VisitAssignmentTarget(*target, scope);
                else Expr(*target, scope, node.range.begin);
            }
            ValueTypes(*node.children.back(), scope, node.range.begin, targets.children.size());
            if (std::any_of(targets.children.begin(), targets.children.end(), [](const AstNode* target) {
                return target->kind != K::Identifier || target->text != "_";
            })) Defer(node, "assignment compatibility and addressability are pending");
            return;
        }
        case K::Increment: case K::Decrement: case K::Send:
            Defer(node, "operand type and addressability checks are pending");
            break;
        case K::Condition: {
            const auto& expression = *node.children.front();
            const auto type = context.Underlying(Expr(expression, scope, expression.range.begin));
            if (!type || context.types[type].kind == TypeKind::External
                || context.types[type].kind == TypeKind::Parameter || context.types[type].kind == TypeKind::Instance) {
                Defer(node, "condition type compatibility is pending");
            } else if (context.nodes[expression.id].role == ReferenceKind::Type
                       || (type != Builtin("bool") && type != Builtin("untyped bool"))) {
                Error(expression, "if or for condition must be boolean");
            }
            return;
        }
        case K::ForClause: case K::Initializer: case K::Post: case K::Else:
        case K::Values: case K::Go: case K::Defer: case K::ExpressionStatement:
        case K::Fallthrough:
            break;
        default:
            Expr(node, scope, node.range.begin);
            return;
    }
    for (const auto* child : node.children) Visit(*child, scope);
}

Context Analyzer::Run(const AstNode& root, std::string filename) {
    context.files.push_back(std::move(filename));
    context.analyzed = true;
    const auto* clause = Child(root, K::Package);
    if (clause) context.package = clause->children.front()->text;
    AddUniverse();
    package = context.AddScope(ScopeKind::Package, universe, clause ? At(*clause) : At(root));
    file = context.AddScope(ScopeKind::File, package, At(root));
    Info(root, file);
    if (clause && context.package == "_") Error(*clause, "blank identifier cannot be the package name");
    CollectPackage(root);

    for (const auto& [id, job] : declarations) {
        if (context.symbols[id].kind == SymbolKind::Type) Resolve(id);
    }
    std::vector<std::pair<const AstNode*, FunctionId>> bodies;
    for (const auto* node : root.children) {
        if (node->kind == K::Method || node->kind == K::Function) {
            SymbolId symbol = 0;
            if (node->kind == K::Function) symbol = context.nodes[node->children.front()->id].symbol;
            const auto id = RegisterFunction(*node, file, symbol);
            bodies.emplace_back(node, id);
        }
    }
    for (const auto& [id, job] : declarations) Resolve(id);
    for (const auto& [node, id] : bodies) {
        if (const auto* body = Child(*node, K::Block)) Visit(*body, context.functions[id].scope, true);
    }
    CheckTypeCycles();
    CheckUnusedVariables();
    return std::move(context);
}
