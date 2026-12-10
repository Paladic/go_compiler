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

    void CheckLongList(const char* prefix, const char* itemPrefix, const char* itemSuffix,
                       const char* separator, const char* suffix) {
        std::string source = prefix;
        for (int index = 0; index < 4096; ++index) {
            if (index) source += separator;
            source += itemPrefix + std::to_string(index) + itemSuffix;
        }
        source += suffix;
        Require(ParseSource(source), "long list rejected");
    }

    void CheckLongLists() {
        CheckLongList("package p\nimport (", "\"lib", "\"", "\n", "\n)");
        CheckLongList("package p;var (", "v", " int", ";", ")");
        CheckLongList("package p;const (", "c", "=1", ";", ";)");
        CheckLongList("package p;type (", "T", " int", ";", ")");
        CheckLongList("package p;type T struct {", "field", " int", "\n", "\n}");
        CheckLongList("package p;type T interface {", "Method", "()", "\n", "\n}");
        CheckLongList("package p;func f(", "p", " int", ",", ",){}");
        CheckLongList("package p;func f()(", "r", " int", ",", "){}");
        CheckLongList("package p;func f[", "T", " any", ",", ",](){}");
        CheckLongList("package p;var x=f(", "", "", ",", ",)");
        CheckLongList("package p;var x F[", "T", "", ",", ",]");
        CheckLongList("package p;var x=[]int{", "", "", ",", ",}");
        CheckLongList("package p;func f(){", "x", "++", ";", "}");
        CheckLongList("package p;func f(){switch x{", "case ", ":", " ", "}}");
        Require(ParseSource("package p;var x chan<-chan int"), "nested channel type rejected");
    }

    void CheckListBoundaries() {
        Require(ParseSource("package p;import(\"fmt\";\"os\");var();const();type()"),
                "group with optional final separator rejected");
        Require(ParseSource("package p;import(\"fmt\";\"os\";)"), "trailing import separator rejected");
        Require(!ParseSource("package p;import(\"fmt\" \"os\")"), "missing import separator accepted");
        Require(!ParseSource("package p;import(\"fmt\";;)"), "duplicate import separator accepted");
        Require(!ParseSource("package p;const(a;b=1)"), "first const spec without initializer accepted");
        Require(ParseSource("package p;const(a=1;b)"), "inherited const expression rejected");
        Require(ParseSource("package p;func f(){switch x{  case 1:;;g(); case 2:;; default:h() }}"),
                "switch with empty statements rejected");
        Require(!ParseSource("package p;func f(){select{case <-c: f() default:}}"),
                "missing select case separator accepted");
        Require(!ParseSource("package p;func f(){switch x.(type){case int: f() default:}}"),
                "missing type switch case separator accepted");
    }

    void CheckGrammarBoundaries() {
        const char* valid[] = {
            "type T int; var a *T; var b **T; var c *[]T; var d *[4]*[]*T",
            "type Box[T, U any] struct{ Value T }; type Alias[T any] = []T",
            "func f[T, U any, V comparable,](x T, y U, rest ...V) (T, U) {return x,y}",
            "type T[P [N][M]int | []string,] int; type U[P *C]int; type V[P *C,] int",
            "type T struct { X[5]int; A,B[6]int; P[T] }; type I interface{ M() (int,error); ~int | ~int64 }",
            "var x=a.b[i].c; var y=a[1:5]; var z=F[int,string](1,); var q=make([]int,2,)",
            "var x=make([]int,); var y=f(values...,); var z=[...]int{1,2,}",
            "var a=(<-chan int)(c); var b=<-chan int(c).x; var c=<-chan<-chan int(v)",
            "func f(){ if x:=interface{ M() }(v); x!=nil {} }",
            "func f(){ for i:=0; i<10; i++{}; for i,v:=range values{_,_=i,v}; for x{}; for{} }",
            "func f(){ switch x{case 1: switch y{case 2:f()}; default:}; select{case <-c: f()} }",
            "func f(){ switch x.(type){case int,string: f(); default: g()}; a: b:; goto a }",
            "func f(){ switch x{case 1: a:; case 2: b:} }"
        };
        const char* invalid[] = {
            "func f( {",
            "func f[T](){}",
            "func f[T, U](){}",
            "func f[T any, U](){}",
            "func f[T any](x T) T",
            "func f(x ...int, y int){}",
            "var x=F[int,,string]",
            "var x=a[1::5]",
            "var x=f(values..., 1)",
            "func f(){ if true{} else return }",
            "func f(){ switch x{case 1: a: case 2:} }",
            "func f(){ select{case <-c: f() case <-d:} }"
        };
        for (const char* source : valid) {
            if (!ParseSource(std::string("package p\n") + source)) {
                throw std::runtime_error(std::string("valid syntax rejected: ") + source);
            }
        }
        for (const char* source : invalid) {
            if (ParseSource(std::string("package p\n") + source)) {
                throw std::runtime_error(std::string("invalid syntax accepted: ") + source);
            }
        }
    }
}

int main() {
    try {
        CheckRepeatedParsing();
        CheckExpressions();
        CheckEncodingAndLiterals();
        CheckTokenValues();
        CheckLongLists();
        CheckListBoundaries();
        CheckGrammarBoundaries();
        std::cout << "Parser state, token values and expression syntax: PASS\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
