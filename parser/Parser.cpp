#include "Parser.h"
#include "LexerSupport.h"
#include "parser.tab.hpp"
#include <limits>

struct yy_buffer_state;
using YY_BUFFER_STATE = yy_buffer_state*;
YY_BUFFER_STATE yy_scan_bytes(const char*, int);
void yy_delete_buffer(YY_BUFFER_STATE);
int yylex_destroy();
void ResetLexer();

int ScanToken();

namespace {
    struct Scanner {
        const std::vector<SourceFile>& files;
        std::size_t next = 0;
        YY_BUFFER_STATE buffer = nullptr;
        bool atBoundary = true;

        ~Scanner() {
            if (buffer) yy_delete_buffer(buffer);
            yylex_destroy();
        }

        bool openNext() {
            const auto& file = files[next++];
            LexerSupport::Reset(file.text, file.name);
            if (file.text.size() > std::size_t(std::numeric_limits<int>::max()) - 2) {
                LexerSupport::Error({1, 1, 1, 1, 0, 0}, "input is too large");
                return false;
            }
            if (!LexerSupport::ValidateSource()) return false;
            const auto skip = file.text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
            if (buffer) yy_delete_buffer(buffer);
            buffer = yy_scan_bytes(file.text.data() + skip, static_cast<int>(file.text.size() - skip));
            ResetLexer();
            atBoundary = false;
            return true;
        }
    };

    Scanner* active = nullptr;
}

int yylex() {
    if (active->atBoundary) {
        if (active->next == active->files.size()) return 0;
        if (!active->openNext()) return LEXICAL_ERROR;
    }
    const int token = ScanToken();
    active->atBoundary = token == FILE_END;
    return token;
}

bool ParseFiles(const std::vector<SourceFile>& files) {
    if (files.empty()) return false;
    Scanner scanner{files};
    active = &scanner;
    const bool success = yyparse() == 0 && !LexerSupport::failed;
    active = nullptr;
    return success;
}

bool ParseSource(const std::string& source, const std::string& filename) {
    return ParseFiles({{filename, source}});
}
