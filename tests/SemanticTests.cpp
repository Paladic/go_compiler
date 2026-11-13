#include "Parser.h"
#include "../semantic/Semantic.h"
#include "../semantic/TableWriter.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>

namespace {
    using namespace Semantic;

    void Require(bool condition, const std::string& message) {
        if (!condition) throw std::runtime_error("semantic test: " + message);
    }

    std::string Source(const char* filename) {
        std::ifstream input(filename, std::ios::binary);
        Require(static_cast<bool>(input), std::string("cannot open ") + filename);
        return {std::istreambuf_iterator<char>(input), {}};
    }

    Context AnalyzeSource(const std::string& source, const char* filename = "<semantic test>") {
        Require(ParseSource(source, filename), std::string("parse failed for ") + filename);
        return Analyze(*astRoot, filename);
    }

    Context AnalyzeFile(const char* filename) {
        return AnalyzeSource(Source(filename), filename);
    }

    bool DiagnosticContains(const Context& context, const std::string& text, Severity severity = Severity::Error) {
        return std::any_of(context.diagnostics.begin(), context.diagnostics.end(), [&](const auto& diagnostic) {
            return diagnostic.severity == severity && diagnostic.site.range.first_line > 0
                && diagnostic.message.find(text) != std::string::npos;
        });
    }

    void NoErrors(const Context& context) {
        for (const auto& diagnostic : context.diagnostics) {
            Require(diagnostic.severity != Severity::Error, diagnostic.message);
        }
    }

    std::vector<SymbolId> Named(const Context& context, const std::string& name) {
        std::vector<SymbolId> result;
        for (SymbolId id = 1; id < context.symbols.size(); ++id) {
            if (context.symbols[id].declaration.file && context.symbols[id].name == name) result.push_back(id);
        }
        return result;
    }

    SymbolId One(const Context& context, const std::string& name) {
        const auto ids = Named(context, name);
        Require(ids.size() == 1, "expected exactly one symbol named " + name);
        return ids.front();
    }

    const ConstantValue& Value(const Context& context, const std::string& name) {
        const auto symbol = One(context, name);
        for (const auto& constant : context.constants) {
            if (constant.symbol == symbol) return constant.value;
        }
        throw std::runtime_error("missing constant " + name);
    }

    void CheckShadowing() {
        const auto context = AnalyzeFile("tests/semantic/shadowing.go");
        NoErrors(context);
        const auto x = Named(context, "x");
        Require(x.size() == 3, "global and shadowed variables need distinct symbols");
        const auto global = context.symbols[x[0]].scope;
        const auto outer = context.symbols[x[1]].scope;
        const auto inner = context.symbols[x[2]].scope;
        Require(context.scopes[global].kind == ScopeKind::Package, "global x scope");
        Require(context.scopes[outer].kind == ScopeKind::Function, "function x scope");
        Require(context.scopes[inner].parent == outer, "inner x scope parent");
        Require(context.Lookup(inner, "x") == x[2] && context.FindLocal(outer, "x") == x[1], "lexical lookup");
        Require(context.Lookup(outer, "x", context.symbols[x[1]].visibleFrom - 1) == x[0], "declaration visibility");
        const auto forward = One(context, "Forward");
        Require(Describe(context, context.symbols[forward].type) == "int", "package forward reference");
        Require(context.functions.size() == 3, "function declaration and closure should both be recorded");
        const auto closure = context.functions.back().scope;
        Require(context.scopes[closure].parent == inner, "closure lexical parent");
        bool rhs = false, captured = false;
        for (const auto& ref : context.nodes) {
            rhs |= ref.role == ReferenceKind::Value && ref.scope == outer && ref.symbol == x[0];
            captured |= ref.role == ReferenceKind::Value && ref.scope == closure && ref.symbol == x[2];
        }
        Require(rhs && captured, "RHS and closure reference different x symbols");
        Require(ParseSource("package next"), "second parse");
        Require(context.symbols[x[2]].name == "x" && context.files.front() == "tests/semantic/shadowing.go",
                "context must own data after parser reset");
    }

    void CheckTypes() {
        const auto context = AnalyzeFile("tests/semantic/types_methods.go");
        NoErrors(context);
        const auto record = context.symbols[One(context, "Record")].type;
        const auto alias = context.symbols[One(context, "Alias")].type;
        const auto distinct = context.symbols[One(context, "Distinct")].type;
        Require(context.types[record].kind == TypeKind::Named && context.Canonical(alias) == record,
                "alias must preserve identity of named type");
        Require(context.Canonical(distinct) == distinct && context.Underlying(record) == context.Underlying(distinct),
                "underlying type must not replace defined type identity");
        const auto& structure = context.types[context.Underlying(record)];
        Require(structure.kind == TypeKind::Struct && structure.fields.size() == 3, "struct fields");
        Require(structure.fields.front().tag == "json:\"name\"", "struct tag value");
        const auto next = context.symbols[structure.fields.back().symbol].type;
        Require(context.types[next].kind == TypeKind::Pointer && context.types[next].base == record,
                "recursive pointer to named type");
        const auto method = One(context, "Update");
        Require(context.types[record].methods == std::vector<SymbolId>{method}, "methods belong to the receiver type");
        const auto& signature = context.types[context.symbols[method].type];
        Require(signature.parameters.size() == 3 && signature.parameters[0].name == "x"
                && signature.parameters[1].name == "y" && signature.parameters[2].variadic,
                "signature parameter order and variadic flag");
        Require(signature.results.size() == 1 && signature.results[0].name == "old", "signature result");
        const auto& convert = context.types[context.symbols[One(context, "Convert")].type];
        Require(convert.typeParameters.size() == 1 && convert.parameters[0].type == convert.typeParameters.front(),
                "method type parameter binding");
        bool conversion = false, index = false, instantiation = false, field = false;
        for (const auto& ref : context.nodes) {
            conversion |= ref.role == ReferenceKind::Conversion && Describe(context, ref.type) == "int";
            index |= ref.role == ReferenceKind::Index && Describe(context, ref.type) == "int";
            instantiation |= ref.role == ReferenceKind::Instantiation;
            field |= ref.role == ReferenceKind::Member && ref.symbol == One(context, "Count");
        }
        Require(conversion && index && instantiation && field, "expression roles must reflect bound symbols and types");
        const auto array = context.Underlying(context.symbols[One(context, "Buffer")].type);
        Require(context.types[array].kind == TypeKind::Array && context.types[array].length == "3", "array length");
    }

    void CheckConstants() {
        const char* filename = "tests/semantic/constants.go";
        const auto source = Source(filename);
        const auto context = AnalyzeSource(source, filename);
        NoErrors(context);
        Require(Value(context, "B").known && Value(context, "B").value == "150", "forward constant evaluation");
        Require(Value(context, "Big").value == "1267650600228229401496703205631", "exact integer exceeds 64 bits");
        Require(Value(context, "Signed").value == "-4", "integer division truncates toward zero");
        Require(Value(context, "Rune").value == "1046" && Value(context, "Rune").kind == ValueKind::Rune, "rune value");
        Require(Value(context, "Second").value == "2" && Value(context, "Third").value == "4", "iota and repeated expressions");
        Require(Value(context, "Float").kind == ValueKind::Float && Value(context, "Float").value == "1.25",
                "decimal constant must retain its exact value");
        Require(Describe(context, context.symbols[One(context, "Byte")].type) == "uint8", "declared constant type");
        Require(Describe(context, context.symbols[One(context, "A")].type) == "untyped int", "untyped constant type");
        std::ostringstream html;
        WriteTables(html, context, source, "../trees/semantic/constants.html");
        Require(html.str().find("1267650600228229401496703205631") != std::string::npos, "HTML uses computed value");
        Require(html.str().find("&lt;script&gt;") != std::string::npos
                && html.str().find("<script>") == std::string::npos, "HTML escapes source and computed string");
        Require(html.str().find("../trees/semantic/constants.html#n") != std::string::npos, "HTML links to AST IDs");
    }

    void CheckScopes() {
        const auto context = AnalyzeFile("tests/semantic/control_scopes.go");
        NoErrors(context);
        for (const auto& [name, kind] : {std::pair{"init", ScopeKind::If}, {"i", ScopeKind::For},
                                         {"element", ScopeKind::For}, {"ok", ScopeKind::Case}}) {
            Require(context.scopes[context.symbols[One(context, name)].scope].kind == kind,
                    std::string("incorrect implicit scope for ") + name);
        }
        const auto cases = Named(context, "value");
        Require(cases.size() == 4, "type switch variables are per-case, plus select receive variable");
        Require(Describe(context, context.symbols[cases[0]].type) == "int"
                && Describe(context, context.symbols[cases[1]].type) == "string"
                && Describe(context, context.symbols[cases[2]].type) == "any", "type switch case binding types");
        Require(context.symbols[cases[0]].scope != context.symbols[cases[1]].scope,
                "type switch case scopes must be distinct");
    }

    void CheckErrors() {
        const auto context = AnalyzeFile("tests/semantic/errors.go");
        Require(context.Result() == Status::Error, "semantic error result");
        for (const auto* message : {"redeclaration of 'global'", "undefined identifier 'MissingType'",
                                    "undefined identifier 'absent'", "redeclaration of 'F'",
                                    "conflicts with a field", "redeclaration of 'Repeat'",
                                    "is not representable as uint8", "initialization cycle",
                                    "redeclaration of 'p'", "no new variables", "more than once on the left",
                                    "unknown struct field 'Unknown'", "has no member 'Missing'"}) {
            Require(DiagnosticContains(context, message), std::string("missing diagnostic: ") + message);
        }
        const auto ok = AnalyzeSource("package p; var x int");
        Require(ok.Result() == Status::Checked, "checked status for supported declaration");
        const auto delayed = AnalyzeSource("package p; const Large = 1e99999");
        Require(delayed.Result() == Status::Incomplete, "deferred status for unsupported evaluation");
        const auto typedFloat = AnalyzeSource("package p;const X float32=1;const Y=X/2");
        NoErrors(typedFloat);
        Require(Value(typedFloat, "Y").value == "0.5", "typed floating-point division");
        const auto arrayLen = AnalyzeSource("package p;var a [3]int;const N=len(a)");
        NoErrors(arrayLen);
        Require(arrayLen.Result() == Status::Incomplete, "array len evaluation must be deferred");
        const auto large = AnalyzeSource("package p;var n=1_000_000_000_000_000_000_000");
        Require(DiagnosticContains(large, "is not representable as int"), "default type of overflowing integer literal");
        const auto shortDecl = AnalyzeSource("package p;func f(x int){x,y:=1,2;_,_=x,y}");
        NoErrors(shortDecl);
        Require(Named(shortDecl, "x").size() == 1 && Named(shortDecl, "y").size() == 1,
                "short declaration must reuse a parameter in the same block");
        const auto imported = AnalyzeSource("package p;import ext \"example.org/lib\";var X ext.Type");
        NoErrors(imported);
        Require(imported.Result() == Status::Incomplete && imported.scopes[imported.symbols[One(imported, "ext")].scope].kind == ScopeKind::File,
                "imports bind in file scope and defer external type resolution");
    }

    void CheckNumericOperations() {
        const auto numbers = AnalyzeSource(
            "package p;const A=0x1.fp2;const B=1.0/3;const C=(1+2i)*(3-4i);"
            "const D=0.1+0.2==0.3;const E=010i;const F float32=16777217;"
            "const G float32=16777219;const H float32=0x1p-150;"
            "const I int8=127.0;const J=0x1p-2i;const K=float32(16777217)");
        NoErrors(numbers);
        Require(Value(numbers, "A").value == "7.75", "hexadecimal fraction");
        Require(Value(numbers, "B").value == "1/3", "exact non-terminating fraction");
        Require(Value(numbers, "C").value == "11+2i", "complex multiplication");
        Require(Value(numbers, "D").value == "true", "exact decimal comparison");
        Require(Value(numbers, "E").value == "10i", "leading zeros in decimal imaginary literal");
        Require(Value(numbers, "F").value == "16777216" && Value(numbers, "G").value == "16777220",
                "float32 ties round to even");
        Require(Value(numbers, "H").value == "0", "float32 halfway below the least subnormal");
        Require(Value(numbers, "I").value == "127", "integral float can initialize a typed integer");
        Require(Value(numbers, "J").value == "0.25i", "hexadecimal imaginary literal");
        Require(Value(numbers, "K").value == "16777216", "constant conversion rounds to destination precision");
        Require(numbers.Result() == Status::Checked, "supported numeric constants should not be deferred");
        Require(AnalyzeFile("tests/valid/literals.go").Result() == Status::Checked, "numeric literals corpus");
        const auto bad = AnalyzeSource(
            "package p;var A float32=1e40;var B complex64=1e40i;const C int8=127.5;"
            "const D=1.0/0.0;func f(){if 1 {};for 1.5 {};_ = 1 + true}");
        for (const auto* message : {"not representable as float32", "not representable as complex64",
                                    "not representable as int8", "division by zero",
                                    "condition must be boolean", "invalid operands"}) {
            Require(DiagnosticContains(bad, message), std::string("missing numeric diagnostic: ") + message);
        }
        const auto conditions = AnalyzeSource(
            "package p;type Flag bool;func f(b Flag){if b {};for 2+2==4 {break};switch 2 {case 2:}}");
        NoErrors(conditions);
        Require(!DiagnosticContains(conditions, "condition type compatibility", Severity::Deferred),
                "known boolean conditions should not be deferred");
    }

    void CheckLocalReadsAndCalls() {
        const auto valid = AnalyzeSource(
            "package p;func f(ch chan int,a any){x:=1;x++;y:=2;"
            "func(){_ = y}();switch k:=a.(type){case int:_=k;case string:};"
            "select {case n:=<-ch:_=n;default:}}");
        NoErrors(valid);
        const auto unused = AnalyzeSource(
            "package p;func f(ch chan int,a any){x:=1;(x)=2;y:=1;y,z:=2,3;_=z;"
            "switch k:=a.(type){case int:};select{case n:=<-ch:}}");
        for (const auto* name : {"x", "y", "k", "n"}) {
            Require(DiagnosticContains(unused, std::string("declared and not used: ") + name),
                    std::string("missing unused-variable diagnostic for ") + name);
        }
        const auto calls = AnalyzeSource(
            "package p;func check(a int8,b string){};func pair()(int8,string);"
            "func spread(x string, more ...int){};func f(s []int){check(4, \"ok\");"
            "check(pair());spread(\"\");spread(\"\", s...)}");
        Require(calls.Result() == Status::Checked, "known fixed, variadic and tuple calls should be checked");
        const auto bad = AnalyzeSource(
            "package p;func check(a int8){};func f(x int,s []int){"
            "check();check(256);check(x);check(s...);x();f0(f0()); huge:=1e310;_=huge};func f0(){}");
        for (const auto* message : {"incorrect number of arguments", "not representable as int8",
                                    "cannot use int as int8", "non-variadic function", "not callable",
                                    "call does not return a value", "not representable as float64"}) {
            Require(DiagnosticContains(bad, message), std::string("missing call diagnostic: ") + message);
        }
    }
}

void CheckSemanticTables() {
    CheckShadowing();
    CheckTypes();
    CheckConstants();
    CheckScopes();
    CheckErrors();
    CheckNumericOperations();
    CheckLocalReadsAndCalls();
}
