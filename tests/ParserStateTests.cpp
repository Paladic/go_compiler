#include "Parser.h"
#include "LexerSupport.h"
#include "parser.tab.hpp"
#include <iostream>
#include <stdexcept>

struct yy_buffer_state;
yy_buffer_state* yy_scan_bytes(const char*, int);
void yy_delete_buffer(yy_buffer_state*);
int yylex_destroy();
int yylex();
void ResetLexer();

namespace {
    void Require(bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    }

    void CheckRepeatedParsing() {
        Require(ParseSource("package p;var x=1"), "initial parse failed");
        Require(!ParseSource("package p;var x=`unclosed"), "unclosed raw string accepted");
        Require(ParseSource("package q\nfunc f(){return}\n"), "scanner state was not reset");
        Require(!ParseSource("package p;var x=@"), "illegal character accepted");
        Require(ParseSource("package p;var x=2"), "parse after lexical error failed");
        Require(!ParseSource("package p;var x="), "missing initializer accepted");
        Require(ParseSource("package p;type G[P(C),]int"), "parse after a missing initializer failed");
        Require(!ParseSource("package p;func f("), "unfinished parameters accepted");
        Require(ParseSource("package p;func f(a,b int){}"), "parse after unfinished parameters failed");
    }

    void CheckExpressions() {
        const char* binary[] = {"||", "&&", "==", "!=", "<", "<=", ">", ">=", "+", "-", "|", "^", "*", "/", "%", "<<", ">>", "&", "&^"};
        const char* unary[] = {"+", "-", "!", "^", "*", "&", "<-"};
        auto check = [](const std::string& expression) {
            if (!ParseSource("package p;var x=" + expression)) {
                throw std::runtime_error("expression rejected: " + expression);
            }
        };
        for (const char* first : binary) {
            for (const char* second : binary) {
                check(std::string("a ") + first + " b " + second + " c");
                check(std::string("(a ") + first + " b) " + second + " c");
                check(std::string("a ") + first + " (b " + second + " c)");
            }
            for (const char* prefix : unary) {
                check(std::string(prefix) + " a " + first + " b");
                check(std::string("a ") + first + " " + prefix + " b");
            }
        }
        for (const char* outer : unary) {
            for (const char* inner : unary) check(std::string(outer) + " " + inner + " a");
        }
    }

    void CheckEncodingAndLiterals() {
        std::string invalid = "package p;var x=\"";
        invalid.push_back(static_cast<char>(0xff));
        invalid += '"';
        Require(!ParseSource(invalid), "invalid UTF-8 accepted");
        invalid = "package p;var x=\"";
        invalid.push_back('\0');
        invalid += '"';
        Require(!ParseSource(invalid), "NUL in source accepted");
        Require(ParseSource(R"(package p;var x="\u0041\377";var r='\U0010FFFF')"), "valid escapes rejected");
        Require(!ParseSource(R"(package p;var x="\uD800")"), "surrogate escape accepted");
        Require(!ParseSource(R"(package p;var r='\U00110000')"), "out-of-range rune accepted");
        Require(ParseSource("package p;var x=1267650600228229401496703205376"), "large constant rejected");
    }

    void CheckTokenValues() {
        const std::string source = R"('A' '\n' '\u0410' '\U0001F600' '\377' '\xFF' 1267650600228229401496703205376 0x1.fp2 12i "raw\n" name)";
        LexerSupport::Reset(source, "<token-test>");
        Require(LexerSupport::ValidateSource(), "token source is invalid");
        yy_buffer_state* buffer = yy_scan_bytes(source.data(), static_cast<int>(source.size()));
        ResetLexer();
        for (long long expected : {65, 10, 1040, 128512, 255, 255}) {
            Require(yylex() == RUNE_LITERAL && yylval.integerValue == expected, "rune token value is wrong");
        }
        Require(yylex() == DECIMAL_LITERAL && *yylval.stringValue == "1267650600228229401496703205376", "integer token was truncated");
        Require(yylex() == HEX_FLOAT_LITERAL && *yylval.stringValue == "0x1.fp2", "float token lost its spelling");
        Require(yylex() == IMAGINARY_LITERAL && *yylval.stringValue == "12i", "imaginary token lost its spelling");
        Require(yylex() == STRING_LITERAL && *yylval.stringValue == R"("raw\n")", "string token lost its spelling");
        Require(yylex() == IDENTIFIER && *yylval.stringValue == "name", "identifier token value is wrong");
        Require(yylex() == SEMICOLON && yylex() == 0, "token stream did not end correctly");
        yy_delete_buffer(buffer);
        yylex_destroy();
    }

    const AstNode* Find(AstKind kind) {
        std::vector<const AstNode*> pending{astRoot};
        while (!pending.empty()) {
            const AstNode* node = pending.back();
            pending.pop_back();
            if (node->kind == kind) return node;
            pending.insert(pending.end(), node->children.rbegin(), node->children.rend());
        }
        return nullptr;
    }

    void CheckLongList(AstKind kind, const char* prefix, const char* itemPrefix,
                       const char* itemSuffix, const char* separator, const char* suffix) {
        constexpr std::size_t count = 4096;
        std::string source = prefix;
        std::vector<std::size_t> starts;
        for (std::size_t index = 0; index < count; ++index) {
            if (index) source += separator;
            starts.push_back(source.size());
            source += itemPrefix + std::to_string(index) + itemSuffix;
        }
        source += suffix;
        Require(ParseSource(source), "long list rejected");
        const AstNode* list = Find(kind);
        Require(list && list->children.size() == count, "long list lost elements");
        for (std::size_t index = 0; index < count; ++index) {
            const std::string item = itemPrefix + std::to_string(index) + itemSuffix;
            const SourceRange range = list->children[index]->range;
            Require(range.begin == starts[index] && range.end == range.begin + item.size(),
                    "long list lost order or item coordinates");
        }
    }

    void CheckLongLists() {
        using K = AstKind;
        CheckLongList(K::Import, "package p\nimport (", "\"lib", "\"", "\n", "\n)");
        CheckLongList(K::VarDeclaration, "package p;var (", "v", " int", ";", ")");
        CheckLongList(K::ConstDeclaration, "package p;const (", "c", "=1", ";", ";)");
        CheckLongList(K::TypeDeclaration, "package p;type (", "T", " int", ";", ")");
        CheckLongList(K::StructType, "package p;type T struct {", "field", " int", "\n", "\n}");
        CheckLongList(K::InterfaceType, "package p;type T interface {", "Method", "()", "\n", "\n}");
        CheckLongList(K::Parameters, "package p;func f(", "p", " int", ",", ",){}");
        CheckLongList(K::Results, "package p;func f()(", "r", " int", ",", "){}");
        CheckLongList(K::TypeParameters, "package p;func f[", "T", " any", ",", ",](){}");
        CheckLongList(K::Arguments, "package p;var x=f(", "", "", ",", ",)");
        CheckLongList(K::TypeArguments, "package p;var x F[", "T", "", ",", ",]");
        CheckLongList(K::LiteralValue, "package p;var x=[]int{", "", "", ",", ",}");
        CheckLongList(K::Block, "package p;func f(){", "x", "++", ";", "}");
        CheckLongList(K::Cases, "package p;func f(){switch x{", "case ", ":", " ", "}}");
        Require(ParseSource("package p;var x chan<-chan int"), "nested channel type rejected");
    }

    void CheckListBoundaries() {
        using K = AstKind;
        Require(ParseSource("package p;import(\"fmt\";\"os\");var();const();type()"),
                "group with optional final separator rejected");
        Require(ParseSource("package p;import(\"fmt\";\"os\";)"), "trailing import separator rejected");
        Require(!ParseSource("package p;import(\"fmt\" \"os\")"), "missing import separator accepted");
        Require(!ParseSource("package p;import(\"fmt\";;)"), "duplicate import separator accepted");
        Require(!ParseSource("package p;const(a;b=1)"), "first const spec without initializer accepted");
        Require(ParseSource("package p;const(a=1;b)"), "inherited const expression rejected");

        const std::string source = "package p;func f(){switch x{  case 1:;;g(); case 2:;; default:h() }}";
        Require(ParseSource(source), "switch with empty statements rejected");
        const AstNode* cases = Find(K::Cases);
        Require(cases && cases->children.size() == 3 && cases->range.begin == source.find("case 1")
                && cases->range.end == source.find("h()") + 3, "incorrect range or order of switch cases");
        const AstNode* emptyCase = cases->children[1]->children.back();
        Require(emptyCase->kind == K::CaseBody && emptyCase->children.empty()
                && emptyCase->range.begin == source.find("case 2:") + 7
                && emptyCase->range.begin == emptyCase->range.end, "incorrect range of an empty case");
        Require(!ParseSource("package p;func f(){select{case <-c: f() default:}}"),
                "missing select case separator accepted");
        Require(!ParseSource("package p;func f(){switch x.(type){case int: f() default:}}"),
                "missing type switch case separator accepted");
    }

    void CheckReceiversAndPost() {
        using K = AstKind;
        Require(ParseSource("package p;type T[A,B any] int;func (u *(T[A,B,]),) M(){}"),
                "generic receiver rejected");
        const AstNode* receiver = Find(K::Receiver);
        const AstNode* type = receiver->children.back();
        const AstNode* names = Find(K::TypeArguments)->children.front();
        Require(receiver->children.size() == 2 && receiver->children.front()->text == "u"
                && type->kind == K::PointerType && type->children.front()->kind == K::Parenthesized
                && names->kind == K::Names && names->children.size() == 2
                && names->children[0]->text == "A" && names->children[1]->text == "B",
                "incorrect AST for a generic receiver");
        for (const char* invalid : {"()", "(a,b T)", "(T,T)", "(...T)", "(u **T)", "(u *(*T))",
                                    "(u pkg.T)", "(u T[A.B])", "(u T[A+1])", "(u []T)"}) {
            Require(!ParseSource(std::string("package p;func ") + invalid + " M(){}"),
                    "invalid method receiver accepted");
        }
        Require(ParseSource("package p;func f(){for i:=0;i<3;i++{}}"),
                "short declaration in for initializer rejected");
        Require(!ParseSource("package p;func f(){for ;;i:=0{}}"),
                "short declaration in for post accepted");
    }

    void CheckAst() {
        using K = AstKind;
        const std::string source = R"(package p
var value = 0xFF + 2 * 3
var large = 1267650600228229401496703205376
var r = '\u0410'
var indexed = xs[1]
var withComma = xs[1,]
var unknown = xs[T]
var instantiated = F[int, []byte]
func f(x, y int) { if x < y { return } }
)";
        Require(ParseSource(source), "AST fixture rejected");
        Require(astRoot && astRoot->kind == K::File && astRoot->id == 1, "missing AST root");
        const AstNode* plus = Find(K::Binary);
        Require(plus && plus->text == "+" && plus->children.back()->kind == K::Binary
                && plus->children.back()->text == "*", "binary operator precedence lost in AST");
        const AstNode* hex = Find(K::HexLiteral);
        Require(hex && hex->text == "0xFF"
                && source.substr(hex->range.begin, hex->range.end - hex->range.begin) == hex->text,
                "hex literal lost its original spelling or source range");
        const AstNode* rune = Find(K::RuneLiteral);
        Require(rune && rune->runeValue == 1040 && rune->text == R"('\u0410')", "rune value lost in AST");
        Require(Find(K::Index) && Find(K::IndexOrInstantiation) && Find(K::Instantiation),
                "square bracket variants are not distinct");
        const AstNode* parameter = Find(K::Parameter);
        Require(parameter && parameter->children.front()->kind == K::Names
                && parameter->children.front()->children.size() == 2, "grouped names lost");

        std::vector<const AstNode*> pending{astRoot};
        std::size_t id = 0;
        bool indexWithComma = false;
        while (!pending.empty()) {
            const AstNode* node = pending.back();
            pending.pop_back();
            Require(node->id == ++id, "AST node IDs are duplicated or out of order");
            Require(node->range.begin <= node->range.end && node->range.end <= source.size(),
                    "AST source range is out of bounds");
            if (node->kind == K::Index && node->trailingComma) indexWithComma = true;
            pending.insert(pending.end(), node->children.rbegin(), node->children.rend());
        }
        Require(indexWithComma, "a trailing comma must not force type arguments");

        Require(ParseSource("package p;var x=a || b && c;var y=a << b + c;var z=a-b-c"),
                "operator precedence examples rejected");
        const AstNode* logical = astRoot->children[1]->children.front()->children.back()->children.front();
        const AstNode* shift = astRoot->children[2]->children.front()->children.back()->children.front();
        const AstNode* subtraction = astRoot->children[3]->children.front()->children.back()->children.front();
        Require(logical->text == "||" && logical->children.back()->text == "&&",
                "logical operators have incorrect precedence");
        Require(shift->text == "+" && shift->children.front()->text == "<<",
                "shift has incorrect precedence");
        Require(subtraction->text == "-" && subtraction->children.front()->text == "-"
                && subtraction->children.back()->kind == K::Identifier, "subtraction is not left-associative");

        Require(ParseSource("package p;type A[P *C,] int;type B[P *C]int"), "bracket declaration rejected");
        const AstNode* typeParameter = Find(K::TypeParameter);
        Require(typeParameter && typeParameter->children.back()->kind == K::PointerType,
                "generic pointer constraint lost its pointer");
        const AstNode* array = Find(K::ArrayType);
        Require(array && array->children.front()->kind == K::Binary, "ambiguous array bound was reclassified");

        Require(ParseSource("package p;var v=<-chan int(c).x"), "channel conversion rejected");
        const AstNode* receive = Find(K::Receive);
        Require(receive && receive->children.front()->kind == K::Selector
                && receive->children.front()->children.front()->kind == K::Conversion,
                "postfix operator was applied outside the channel receive");

        Require(!ParseSource("package p;func f(){user.age := 20}"), "selector accepted before :=");
        Require(!astRoot, "failed validation left a published root");
        Require(ParseSource("package p;func f(){user.age = 20}") && Find(K::Assignment),
                "ordinary selector assignment rejected after failed parse");
    }
}

void CheckSemanticTables();

int main() {
    try {
        CheckRepeatedParsing();
        CheckExpressions();
        CheckEncodingAndLiterals();
        CheckTokenValues();
        CheckLongLists();
        CheckListBoundaries();
        CheckReceiversAndPost();
        CheckAst();
        CheckSemanticTables();
        std::cout << "Parser state, token values, expression syntax, AST shape and semantic tables: PASS\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
