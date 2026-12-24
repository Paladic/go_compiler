%code requires {
    #include "SourceRange.h"
    #include <string>
    #define YYLTYPE_IS_TRIVIAL 1
    #define YYLLOC_DEFAULT(Current, Rhs, N) \
        MergeSourceRange(Current, YYRHSLOC(Rhs, (N) ? 1 : 0), \
                         YYRHSLOC(Rhs, N), YYRHSLOC(Rhs, 0), N)
}

%define lr.type canonical-lr
%expect 0
%locations
%define parse.trace
%define parse.error detailed
%define api.location.type {SourceRange}

%code {
    #include "LexerSupport.h"

    int yylex();
    void yyerror(const char* message);
}

%union {
    long long integerValue;
    const std::string* stringValue;
}

%token <stringValue> DECIMAL_LITERAL
%token <stringValue> BINARY_LITERAL
%token <stringValue> OCTAL_LITERAL
%token <stringValue> HEX_LITERAL
%token <integerValue> RUNE_LITERAL
%token <stringValue> FLOAT_LITERAL
%token <stringValue> HEX_FLOAT_LITERAL
%token <stringValue> IMAGINARY_LITERAL
%token <stringValue> IDENTIFIER
%token <stringValue> STRING_LITERAL
%token <stringValue> RAW_STRING_LITERAL

%token KW_BREAK
%token KW_DEFAULT
%token KW_FUNC
%token KW_CASE
%token KW_STRUCT
%token KW_MAP
%token KW_ELSE
%token KW_PACKAGE
%token KW_SWITCH
%token KW_CONST
%token KW_IF
%token KW_TYPE
%token KW_CONTINUE
%token KW_FOR
%token KW_RANGE
%token KW_IMPORT
%token KW_RETURN
%token KW_VAR
%token KW_INTERFACE
%token KW_SELECT
%token KW_DEFER
%token KW_GO
%token KW_CHAN
%token KW_GOTO
%token KW_FALLTHROUGH

%token PLUS "+"
%token MINUS "-"
%token MULTIPLY "*"
%token DIVIDE "/"
%token MODULO "%"
%token BIT_AND "&"
%token BIT_OR "|"
%token BIT_XOR "^"
%token BIT_CLEAR "&^"
%token LEFT_SHIFT "<<"
%token RIGHT_SHIFT ">>"
%token LOGICAL_AND "&&"
%token LOGICAL_OR "||"
%token LOGICAL_NOT "!"
%token EQUAL "=="
%token NOT_EQUAL "!="
%token LESS "<"
%token LESS_EQUAL "<="
%token GREATER ">"
%token GREATER_EQUAL ">="
%token ASSIGN "="
%token PLUS_ASSIGN "+="
%token MINUS_ASSIGN "-="
%token MULTIPLY_ASSIGN "*="
%token DIVIDE_ASSIGN "/="
%token MODULO_ASSIGN "%="
%token BIT_AND_ASSIGN "&="
%token BIT_OR_ASSIGN "|="
%token BIT_XOR_ASSIGN "^="
%token BIT_CLEAR_ASSIGN "&^="
%token LEFT_SHIFT_ASSIGN "<<="
%token RIGHT_SHIFT_ASSIGN ">>="
%token DECLARE_ASSIGN ":="
%token INCREMENT "++"
%token DECREMENT "--"
%token LEFT_PAREN "("
%token RIGHT_PAREN ")"
%token LEFT_BRACKET "["
%token RIGHT_BRACKET "]"
%token LEFT_BRACE "{"
%token RIGHT_BRACE "}"
%token COMMA ","
%token COLON ":"
%token DOT "."
%token SEMICOLON ";"
%token FILE_END
%token LEXICAL_ERROR
%token CHANNEL_ARROW "<-"
%token ELLIPSIS "..."
%token TILDE "~"

%left LOGICAL_OR
%left LOGICAL_AND
%left EQUAL NOT_EQUAL LESS LESS_EQUAL GREATER GREATER_EQUAL
%left PLUS MINUS BIT_OR BIT_XOR
%left MULTIPLY DIVIDE MODULO LEFT_SHIFT RIGHT_SHIFT BIT_AND BIT_CLEAR
%start program

%%
program: file
    | program file
    ;

file: KW_PACKAGE IDENTIFIER ";" imports declarations FILE_END
    ;

imports: %empty
    | imports KW_IMPORT import_spec ";"
    | imports KW_IMPORT "(" paths optional_semicolon ")" ";"
    | imports KW_IMPORT "(" ")" ";"
    ;

import_spec: string_literal
    | IDENTIFIER string_literal
    | "." string_literal
    ;

paths: import_spec
    | paths ";" import_spec
    ;

declarations: %empty
    | declarations declaration ";"
    | declarations function ";"
    ;

declaration: KW_VAR variable
    | KW_VAR "(" variables optional_semicolon ")"
    | KW_VAR "(" ")"
    | KW_CONST constant
    | KW_CONST "(" constants optional_semicolon ")"
    | KW_CONST "(" ")"
    | KW_TYPE IDENTIFIER type
    | KW_TYPE "(" type_specs optional_semicolon ")"
    | KW_TYPE "(" ")"
    ;

constant: names "=" expressions
    | names type "=" expressions
    ;

constants: constant
    | constants ";" constant
    ;

type_specs: IDENTIFIER type
    | type_specs ";" IDENTIFIER type
    ;

variables: variable
    | variables ";" variable
    ;

variable: names type
    | names "=" expressions
    | names type "=" expressions
    ;

names: IDENTIFIER
    | names "," IDENTIFIER
    ;

type: IDENTIFIER
    | KW_FUNC function_inputs result
    | "*" type
    | literal_type
    | KW_STRUCT "{" "}"
    | KW_STRUCT "{" fields optional_semicolon "}"
    ;

literal_type: "[" "]" type
    | "[" expression "]" type
    | KW_MAP "[" type "]" type
    ;

fields: names type
    | fields ";" names type
    ;

function: KW_FUNC IDENTIFIER parameters result block
    | KW_FUNC parameters IDENTIFIER parameters result block
    ;

result: %empty
    | type
    | "(" types optional_comma ")"
    ;

types: type
    | types "," type
    ;

function_inputs: "(" ")"
    | "(" types optional_comma ")"
    | "(" "..." type optional_comma ")"
    | "(" types "," "..." type optional_comma ")"
    ;

parameters: "(" ")"
    | "(" parameter_list optional_comma ")"
    | "(" IDENTIFIER "..." type optional_comma ")"
    | "(" parameter_list "," IDENTIFIER "..." type optional_comma ")"
    ;

parameter_list: names type
    | parameter_list "," names type
    ;

block: "{" statements optional_semicolons "}"
    ;

statements: %empty
    | statement
    | statements semicolons statement
    ;

optional_semicolons: %empty
    | semicolons
    ;

semicolons: ";"
    | semicolons ";"
    ;

statement: declaration
    | simple_statement
    | block
    | if_statement
    | for_statement
    | switch_statement
    | KW_GO call
    | KW_DEFER call
    | KW_RETURN
    | KW_RETURN expressions
    | KW_BREAK
    | KW_CONTINUE
    ;

simple_statement: call
    | expressions "=" expressions
    | expressions ":=" expressions
    | expression "+=" expression
    | expression "-=" expression
    | expression "*=" expression
    | expression "/=" expression
    | expression "%=" expression
    | expression "&=" expression
    | expression "|=" expression
    | expression "^=" expression
    | expression "&^=" expression
    | expression "<<=" expression
    | expression ">>=" expression
    | expression "++"
    | expression "--"
    ;

if_statement: KW_IF condition block
    | KW_IF condition block KW_ELSE block
    | KW_IF condition block KW_ELSE if_statement
    ;

condition: expression
    | optional_simple ";" expression
    ;

for_statement: KW_FOR block
    | KW_FOR expression block
    | KW_FOR KW_RANGE expression block
    | KW_FOR expressions ":=" KW_RANGE expression block
    | KW_FOR expressions "=" KW_RANGE expression block
    | KW_FOR optional_simple ";" optional_expression ";" optional_simple block
    ;

optional_simple: %empty
    | simple_statement
    ;

optional_expression: %empty
    | expression
    ;

switch_statement: KW_SWITCH optional_expression switch_body
    | KW_SWITCH optional_simple ";" optional_expression switch_body
    ;

switch_body: "{" cases "}"
    ;

cases: %empty
    | cases case_clause
    ;

case_clause: case_label branch_body
    | case_label branch_body KW_FALLTHROUGH semicolons
    ;

branch_body: %empty
    | branch_body statement ";"
    | branch_body ";"
    ;

case_label: KW_CASE expressions ":"
    | KW_DEFAULT ":"
    ;

expressions: expression
    | expressions "," expression
    ;

expression: unary_expression
    | expression "||" expression
    | expression "&&" expression
    | expression "==" expression
    | expression "!=" expression
    | expression "<" expression
    | expression "<=" expression
    | expression ">" expression
    | expression ">=" expression
    | expression "+" expression
    | expression "-" expression
    | expression "*" expression
    | expression "/" expression
    | expression "%" expression
    | expression "&" expression
    | expression "|" expression
    | expression "^" expression
    | expression "&^" expression
    | expression "<<" expression
    | expression ">>" expression
    ;

unary_expression: primary_expression
    | "!" unary_expression
    | "-" unary_expression
    | "+" unary_expression
    | "*" unary_expression
    | "&" unary_expression
    | "^" unary_expression
    ;

primary_expression: IDENTIFIER
    | literal_type literal_body
    | KW_FUNC parameters result block
    | literal
    | "(" expression ")"
    | primary_expression "." IDENTIFIER
    | primary_expression "." "(" type ")"
    | primary_expression "[" expression "]"
    | primary_expression "[" optional_expression ":" optional_expression "]"
    | primary_expression "[" optional_expression ":" expression ":" expression "]"
    | call
    ;

call: primary_expression "(" ")"
    | primary_expression "(" expressions optional_comma ")"
    | primary_expression "(" expressions "..." optional_comma ")"
    ;

literal_body: "{" "}"
    | "{" elements optional_comma "}"
    ;

elements: element
    | elements "," element
    ;

element: expression
    | expression ":" expression
    ;

literal: DECIMAL_LITERAL
    | BINARY_LITERAL
    | OCTAL_LITERAL
    | HEX_LITERAL
    | FLOAT_LITERAL
    | HEX_FLOAT_LITERAL
    | IMAGINARY_LITERAL
    | RUNE_LITERAL
    | string_literal
    ;

string_literal: STRING_LITERAL
    | RAW_STRING_LITERAL
    ;

optional_semicolon: %empty
    | ";"
    ;

optional_comma: %empty
    | ","
    ;
%%
void yyerror(const char* message) {
    if (!LexerSupport::failed) LexerSupport::Error(yylloc, message);
}
