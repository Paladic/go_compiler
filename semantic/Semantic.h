#pragma once

#include "SourceRange.h"
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct AstNode;

namespace Semantic {
    using SymbolId = std::size_t;
    using TypeId = std::size_t;
    using ScopeId = std::size_t;
    using FunctionId = std::size_t;
    using FileId = std::size_t;

    struct Site {
        FileId file = 0;
        std::size_t node = 0;
        SourceRange range{};
    };

    enum class SymbolKind { Variable, Constant, Function, Method, Type, TypeParameter, Parameter,
                            Result, Receiver, Field, Import, Builtin };
    enum class ScopeKind { Universe, Package, File, Function, Signature, TypeParameters,
                           Block, If, For, Switch, Case, Members };
    enum class TypeKind { Basic, Untyped, Named, Alias, Pointer, Array, Slice, Struct, Interface,
                          Function, Channel, Map, Parameter, Instance, Union, Approximation, External };
    enum class ValueKind { Unknown, Integer, Rune, Float, Complex, String, Boolean };
    enum class ReferenceKind { Unresolved, Declaration, Value, Type, Member, Blank,
                               Call, Conversion, Index, Instantiation };
    enum class Severity { Error, Deferred };
    enum class Status { Checked, Incomplete, Error, NotAnalyzed };

    struct Symbol {
        std::string name;
        SymbolKind kind;
        ScopeId scope;
        Site declaration;
        TypeId type = 0;
        std::size_t visibleFrom = 0;
        std::string importPath;
        bool provisional = false;
    };

    struct Scope {
        ScopeKind kind;
        ScopeId parent;
        Site declaration;
        FunctionId function;
        std::vector<SymbolId> symbols;
        std::unordered_map<std::string, SymbolId> bindings;
    };

    struct Parameter {
        std::string name;
        TypeId type = 0;
        SymbolId symbol = 0;
        Site declaration;
        bool variadic = false;
    };

    struct Field {
        SymbolId symbol;
        std::string tag;
        bool embedded;
    };

    struct Type {
        TypeKind kind;
        std::string name;
        Site declaration;
        TypeId base = 0; // Definition RHS, alias target, element, or generic origin.
        TypeId key = 0;
        Site arrayLength;
        std::string length;
        std::string direction;
        std::vector<TypeId> arguments;
        std::vector<TypeId> typeParameters;
        std::vector<Parameter> parameters;
        std::vector<Parameter> results;
        std::vector<Field> fields;
        std::vector<SymbolId> methods;
        ScopeId memberScope = 0;
    };

    struct Function {
        SymbolId symbol = 0;
        TypeId signature = 0;
        ScopeId scope = 0;
        TypeId receiverBase = 0;
        Parameter receiver;
        Site declaration;
    };

    struct Fraction {
        std::string numerator = "0";
        std::string denominator = "1";
    };

    struct ExactNumber {
        Fraction real;
        Fraction imaginary;
    };

    struct ConstantValue {
        ValueKind kind = ValueKind::Unknown;
        // Display text or decoded string/boolean data. Fractions retain their exact components below.
        std::string value;
        bool known = false;
        std::optional<ExactNumber> exact = std::nullopt;
    };

    struct Constant {
        SymbolId symbol;
        Site specification;
        Site expression;
        ConstantValue value;
    };

    struct NodeInfo {
        ScopeId scope = 0;
        SymbolId symbol = 0;
        TypeId type = 0;
        ReferenceKind role = ReferenceKind::Unresolved;
    };

    struct Diagnostic {
        Severity severity;
        Site site;
        std::string message;
    };

    struct Context {
        std::string package;
        std::vector<std::string> files;
        // ID 0 denotes absence in each indexed table.
        std::vector<Scope> scopes{Scope{}};
        std::vector<Symbol> symbols{Symbol{}};
        std::vector<Type> types{Type{}};
        std::vector<Function> functions{Function{}};
        std::vector<Constant> constants;
        std::vector<NodeInfo> nodes; // AST IDs for the current file.
        std::vector<Diagnostic> diagnostics;
        bool analyzed = false;

        ScopeId AddScope(ScopeKind kind, ScopeId parent, Site declaration = {}, FunctionId function = 0);
        SymbolId Declare(Symbol symbol, bool bind = true);
        SymbolId FindLocal(ScopeId scope, const std::string& name) const;
        SymbolId Lookup(ScopeId scope, const std::string& name,
                        std::size_t at = std::numeric_limits<std::size_t>::max()) const;
        TypeId AddType(Type type);
        TypeId Canonical(TypeId type) const;
        TypeId Underlying(TypeId type) const;
        Status Result() const;
    };

    Context Analyze(const AstNode& root, std::string filename);

    std::string_view Name(SymbolKind kind);
    std::string_view Name(ScopeKind kind);
    std::string_view Name(TypeKind kind);
    std::string_view Name(ValueKind kind);
    std::string_view Name(ReferenceKind kind);
    std::string_view Name(Status status);
    std::string Describe(const Context& context, TypeId type);
}
