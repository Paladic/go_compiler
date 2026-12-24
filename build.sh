#!/bin/sh
set -eu
cd "$(dirname "$0")"
mkdir -p build/generated
bison -Wall -Wcounterexamples -Werror=conflicts-sr -Werror=conflicts-rr \
    -v --report=state,solved -d -o build/generated/parser.tab.cpp parser/parser.y
flex -o build/generated/scanner.cpp lexer/lexer.l
g++ -std=c++17 -Wall -Wextra -O2 -Iparser -Ilexer -Ibuild/generated \
    parser/main.cpp parser/Parser.cpp lexer/LexerSupport.cpp \
    build/generated/parser.tab.cpp build/generated/scanner.cpp -o build/parser-linux
if [ "${1:-}" = "--test" ]; then
    export PARSER_EXECUTABLE="$PWD/build/parser-linux"
    node tools/Check-Subset.cjs
    node tools/Check-Project.cjs
    node tools/Check-Boundaries.cjs
    node tools/Check-GrammarDocs.cjs
fi
