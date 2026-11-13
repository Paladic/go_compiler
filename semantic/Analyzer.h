#pragma once

#include "Semantic.h"
#include "ast/Ast.h"
#include <map>
#include <optional>
#include <set>

namespace Semantic {
    using K = AstKind;

    const AstNode* Child(const AstNode& node, K kind);
    const AstNode& Unparen(const AstNode& node);
    bool ExplicitType(const AstNode& node);
    std::optional<std::string> DecodeString(const AstNode& node);
    ConstantValue Literal(const AstNode& node);
    ConstantValue ConstantUnary(std::string_view op, const ConstantValue& value);
    ConstantValue ConstantBinary(std::string_view op, const ConstantValue& left, const ConstantValue& right);
    bool FitsInteger(std::string_view value, std::string_view type);
    bool ZeroConstant(const ConstantValue& value);
    std::optional<std::string> IntegralValue(const ConstantValue& value);
    bool IsFloatingType(std::string_view type);
    std::optional<ConstantValue> RoundNumeric(const ConstantValue& value, std::string_view type);

    class Analyzer {
    public:
        Context Run(const AstNode& root, std::string filename);

    private:
        struct Declaration {
            const AstNode* definition;
            ScopeId scope;
            const AstNode* type;
            const AstNode* value;
            std::optional<std::size_t> iota;
            std::size_t at;
            std::size_t valueIndex = 0;
            std::size_t arity = 1;
            enum class State { Waiting, Resolving, Done } state = State::Waiting;
        };

        Context context;
        ScopeId universe = 0;
        ScopeId package = 0;
        ScopeId file = 0;
        std::map<SymbolId, Declaration> declarations;
        std::unordered_map<SymbolId, std::size_t> constants;
        std::unordered_map<std::string, TypeId> builtinTypes;
        std::unordered_map<std::size_t, TypeId> typeNodes;
        std::unordered_map<std::size_t, TypeId> expressionTypes;
        std::unordered_map<TypeId, TypeId> pointers;
        std::set<SymbolId> readVariables;
        std::map<SymbolId, const AstNode*> localVariables;
        std::vector<std::pair<const AstNode*, std::vector<SymbolId>>> typeSwitchVariables;
        std::set<std::pair<std::size_t, std::string>> reported;
        bool dotImport = false;
        bool implicitImport = false;

        Site At(const AstNode& node) const;
        NodeInfo& Info(const AstNode& node, ScopeId scope);
        void Report(Severity severity, const AstNode& node, std::string message);
        void Error(const AstNode& node, std::string message);
        void Defer(const AstNode& node, std::string message);
        SymbolId Declare(const AstNode& node, ScopeId scope, SymbolKind kind, TypeId type = 0,
                         std::size_t visibleFrom = 0, bool bind = true);
        SymbolId Reference(const AstNode& node, ScopeId scope, std::size_t at, bool qualifier = false,
                           bool read = true);
        TypeId Builtin(std::string_view name) const;
        TypeId NewType(TypeKind kind, const AstNode* node = nullptr, std::string name = {});
        void AddUniverse();
        void Imports(const AstNode& group);
        void CollectPackage(const AstNode& root);
        void RegisterGroup(const AstNode& group, ScopeId target, ScopeId lookup, bool global);
        void Resolve(SymbolId id);
        void CheckTypeCycles();
        void CheckUnusedVariables();
        void VisitAssignmentTarget(const AstNode& node, ScopeId scope);
        void Visit(const AstNode& node, ScopeId scope, bool reuseBlock = false);
        void VisitCases(const AstNode& node, ScopeId scope);
        void BindShort(const AstNode& node, ScopeId scope, const std::vector<TypeId>& types);
        std::vector<TypeId> ValueTypes(const AstNode& node, ScopeId scope, std::size_t at, std::size_t arity);
        TypeId DefaultType(TypeId type) const;

        TypeId ReadType(const AstNode& node, ScopeId scope, std::size_t at);
        TypeId TypeExpression(const AstNode& node, ScopeId scope, std::size_t at);
        TypeId ResolveQualifiedType(const AstNode& node, ScopeId scope, std::size_t at);
        TypeId Instantiate(const AstNode& node, TypeId origin, const AstNode& arguments,
                           ScopeId scope, std::size_t at);
        TypeId Pointer(TypeId base, const AstNode* node = nullptr);
        void ReadStruct(TypeId id, const AstNode& node, ScopeId scope, std::size_t at);
        void ReadInterface(TypeId id, const AstNode& node, ScopeId scope, std::size_t at);
        std::vector<TypeId> TypeParameters(const AstNode* list, ScopeId scope);
        TypeId Signature(const AstNode& node, ScopeId scope, std::size_t at, bool ownScope = false);
        std::vector<Parameter> Parameters(const AstNode* list, ScopeId scope, std::size_t at);
        void BindParameters(std::vector<Parameter>& items, const AstNode* list, ScopeId scope, SymbolKind kind);
        FunctionId RegisterFunction(const AstNode& node, ScopeId parent, SymbolId symbol = 0);
        void RegisterReceiver(FunctionId id, const AstNode& receiver, ScopeId lookup);

        TypeId Expr(const AstNode& node, ScopeId scope, std::size_t at);
        TypeId Selector(const AstNode& node, ScopeId scope, std::size_t at);
        TypeId Call(const AstNode& node, ScopeId scope, std::size_t at);
        bool CheckArgument(const AstNode& node, TypeId actual, TypeId expected, bool hasValue);
        TypeId Brackets(const AstNode& node, ScopeId scope, std::size_t at);
        void LiteralElements(const AstNode& node, TypeId type, ScopeId scope, std::size_t at);
        SymbolId FindMember(TypeId type, const std::string& name, bool fieldsOnly, bool& complete) const;
        TypeId IndexElement(TypeId type) const;
        ConstantValue KnownValue(const AstNode& node) const;
        void ApplyConstantType(const AstNode& node, ConstantValue& value, TypeId type);
        ConstantValue Evaluate(const AstNode& node, const Declaration& declaration);
        TypeId ConstantConversion(const AstNode& node, ScopeId scope, std::size_t at) const;
        TypeId ValueType(ValueKind kind) const;
    };
}
