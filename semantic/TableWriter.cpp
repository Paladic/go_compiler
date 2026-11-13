#include "TableWriter.h"

#include <algorithm>
#include <ostream>

using namespace Semantic;

namespace {
    void Text(std::ostream& out, std::string_view text) {
        for (char ch : text) {
            switch (ch) {
                case '&': out << "&amp;"; break;
                case '<': out << "&lt;"; break;
                case '>': out << "&gt;"; break;
                case '"': out << "&quot;"; break;
                case '\'': out << "&#39;"; break;
                default: out << ch; break;
            }
        }
    }

    std::string LocalUrl(std::string_view path) {
        if (path.empty() || path.front() == '/' || path.front() == '\\') return {};
        std::string result;
        constexpr char hex[] = "0123456789ABCDEF";
        for (const unsigned char ch : path) {
            if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')
                || ch == '-' || ch == '_' || ch == '.' || ch == '~' || ch == '/') {
                result += static_cast<char>(ch);
            } else if (ch == '\\') {
                result += '/';
            } else {
                result += '%';
                result += hex[ch >> 4];
                result += hex[ch & 15];
            }
        }
        return result;
    }

    void Ref(std::ostream& out, std::string_view target, std::size_t id, std::string_view label = {}) {
        if (!id) {
            out << "<span class=\"muted\">—</span>";
            return;
        }
        out << "<a href=\"#" << target << id << "\">";
        if (label.empty()) out << '#' << id;
        else Text(out, label);
        out << "</a>";
    }

    void SiteLink(std::ostream& out, Site site, std::string_view tree, bool withRange = true) {
        if (withRange && site.range.first_line > 0) {
            out << site.range.first_line << ':' << site.range.first_column << ' ';
        }
        if (!site.node) return;
        if (!tree.empty()) out << "<a href=\"" << tree << "#n" << site.node << "\">";
        out << "AST #" << site.node;
        if (!tree.empty()) out << "</a>";
    }

    void TypeLink(std::ostream& out, const Context& context, TypeId id) {
        if (!id) {
            out << "<span class=\"muted\">unresolved</span>";
            return;
        }
        Ref(out, "type-", id, Describe(context, id));
    }

    std::string Quoted(std::string_view value) {
        std::string text = "\"";
        constexpr char hex[] = "0123456789abcdef";
        for (const unsigned char ch : value) {
            if (ch == '"' || ch == '\\') {
                text += '\\';
                text += static_cast<char>(ch);
            } else if (ch == '\n') text += "\\n";
            else if (ch == '\r') text += "\\r";
            else if (ch == '\t') text += "\\t";
            else if (ch < 0x20 || ch >= 0x7f) {
                // Go strings may contain arbitrary bytes.
                text += "\\x";
                text += hex[ch >> 4];
                text += hex[ch & 15];
            } else text += static_cast<char>(ch);
        }
        return text + '"';
    }

    void StartTable(std::ostream& out, std::initializer_list<std::string_view> headings) {
        out << "<div class=\"table\"><table><thead><tr>";
        for (const auto heading : headings) {
            out << "<th>";
            Text(out, heading);
            out << "</th>";
        }
        out << "</tr></thead><tbody>\n";
    }

    void EndTable(std::ostream& out) {
        out << "</tbody></table></div>\n";
    }

    void Symbols(std::ostream& out, const Context& context, std::string_view tree, bool universe) {
        bool any = false;
        for (std::size_t id = 1; id < context.symbols.size(); ++id) {
            const auto& symbol = context.symbols[id];
            const auto& scope = context.scopes[symbol.scope];
            if ((scope.kind == ScopeKind::Universe) != universe) continue;
            if (!any) StartTable(out, {"ID", "Имя", "Категория", "Тип", "Область", "Позиция"});
            any = true;
            out << "<tr id=\"symbol-" << id << "\"><td>#" << id << "</td><td><code>";
            Text(out, symbol.name);
            out << "</code>";
            if (symbol.kind == SymbolKind::Import) {
                out << "<br><small>";
                Text(out, symbol.importPath);
                if (symbol.provisional) out << " · предварительное имя";
                out << "</small>";
            }
            out << "</td><td>" << Name(symbol.kind) << "</td><td>";
            TypeLink(out, context, symbol.type);
            out << "</td><td>";
            Ref(out, "scope-", symbol.scope, Name(scope.kind));
            out << "</td><td>";
            SiteLink(out, symbol.declaration, tree);
            out << "</td></tr>\n";
        }
        if (any) EndTable(out);
        else out << "<p class=\"muted\">Нет объявленных символов.</p>";
    }

    void Scopes(std::ostream& out, const Context& context, std::string_view tree) {
        if (context.scopes.size() <= 1) {
            out << "<p class=\"muted\">Нет областей видимости.</p>";
            return;
        }
        std::vector<std::vector<ScopeId>> children(context.scopes.size());
        for (ScopeId id = 1; id < context.scopes.size(); ++id) children[context.scopes[id].parent].push_back(id);
        std::vector<std::pair<ScopeId, unsigned>> pending{{1, 0}};
        StartTable(out, {"Область", "Родительская", "Символы", "Узел AST"});
        while (!pending.empty()) {
            const auto [id, depth] = pending.back();
            pending.pop_back();
            const auto& scope = context.scopes[id];
            out << "<tr id=\"scope-" << id << "\"><td style=\"padding-inline-start:"
                << 1 + std::min(depth, 12u) << "rem\">#" << id << ' ' << Name(scope.kind) << "</td><td>";
            Ref(out, "scope-", scope.parent);
            out << "</td><td>";
            if (scope.kind == ScopeKind::Universe) {
                out << "<a href=\"#universe-symbols\">" << scope.symbols.size() << " предопределённых имён</a>";
            } else {
                bool comma = false;
                for (const auto symbol : scope.symbols) {
                    if (comma) out << ", ";
                    Ref(out, "symbol-", symbol, context.symbols[symbol].name);
                    comma = true;
                }
            }
            out << "</td><td>";
            SiteLink(out, scope.declaration, tree);
            out << "</td></tr>\n";
            for (auto child = children[id].rbegin(); child != children[id].rend(); ++child) {
                pending.emplace_back(*child, depth + 1);
            }
        }
        EndTable(out);
    }

    void TypeList(std::ostream& out, const Context& context, const std::vector<TypeId>& ids) {
        for (std::size_t i = 0; i < ids.size(); ++i) {
            if (i) out << ", ";
            TypeLink(out, context, ids[i]);
        }
    }

    void Types(std::ostream& out, const Context& context, std::string_view tree, bool predefined) {
        bool any = false;
        for (TypeId id = 1; id < context.types.size(); ++id) {
            const auto& type = context.types[id];
            if ((!type.declaration.file) != predefined) continue;
            if (!any) StartTable(out, {"ID", "Тип", "Категория", "Структура", "Позиция"});
            any = true;
            out << "<tr id=\"type-" << id << "\"><td>#" << id << "</td><td><code>";
            Text(out, Describe(context, id));
            out << "</code></td><td>" << Name(type.kind) << "</td><td>";
            if (type.kind == TypeKind::Named) {
                out << "Правая часть ";
                TypeLink(out, context, type.base);
                out << "<br>Underlying ";
                TypeLink(out, context, context.Underlying(id));
            } else if (type.kind == TypeKind::Alias) {
                out << "Цель ";
                TypeLink(out, context, type.base);
            } else if (type.base) {
                out << (type.kind == TypeKind::Parameter ? "Ограничение " : "Базовый тип ");
                TypeLink(out, context, type.base);
            }
            if (type.key) {
                out << "<br>Ключ ";
                TypeLink(out, context, type.key);
            }
            if (!type.typeParameters.empty()) {
                out << "<br>Параметры ";
                TypeList(out, context, type.typeParameters);
            }
            if (!type.arguments.empty()) {
                out << "<br>Компоненты ";
                TypeList(out, context, type.arguments);
            }
            if (type.arrayLength.node) {
                out << "<br>Длина ";
                SiteLink(out, type.arrayLength, tree);
            }
            if (!type.fields.empty() || !type.methods.empty()) {
                out << "<br><a href=\"#members-" << id << "\">Поля и методы</a>";
            }
            out << "</td><td>";
            SiteLink(out, type.declaration, tree);
            out << "</td></tr>\n";
        }
        if (any) EndTable(out);
        else out << "<p class=\"muted\">Нет пользовательских типов.</p>";
    }

    void Members(std::ostream& out, const Context& context, std::string_view tree) {
        bool any = false;
        for (TypeId id = 1; id < context.types.size(); ++id) {
            const auto& type = context.types[id];
            if (type.fields.empty() && type.methods.empty()) continue;
            any = true;
            out << "<h3 id=\"members-" << id << "\">";
            TypeLink(out, context, id);
            out << " · #" << id << "</h3>\n";
            StartTable(out, {"Имя", "Категория", "Тип", "Тег", "Позиция"});
            auto row = [&](SymbolId symbol, std::string_view category, std::string_view tag) {
                const auto& item = context.symbols[symbol];
                out << "<tr><td>";
                Ref(out, "symbol-", symbol, item.name);
                out << "</td><td>" << category << "</td><td>";
                TypeLink(out, context, item.type);
                out << "</td><td><code>";
                if (!tag.empty()) Text(out, Quoted(tag));
                out << "</code></td><td>";
                SiteLink(out, item.declaration, tree);
                out << "</td></tr>\n";
            };
            for (const auto& field : type.fields) row(field.symbol, field.embedded ? "Embedded field" : "Field", field.tag);
            for (const auto method : type.methods) row(method, "Method", {});
            EndTable(out);
        }
        if (!any) out << "<p class=\"muted\">Нет полей и методов.</p>";
    }

    std::string FunctionName(const Context& context, FunctionId id) {
        const auto& fn = context.functions[id];
        if (fn.symbol) return context.symbols[fn.symbol].name;
        return fn.receiver.declaration.node ? "Метод" : "Литерал функции";
    }

    void FunctionTables(std::ostream& out, const Context& context, std::string_view tree) {
        if (context.functions.size() <= 1) {
            out << "<p class=\"muted\">Нет функций и методов.</p>";
            return;
        }
        for (FunctionId id = 1; id < context.functions.size(); ++id) {
            const auto& fn = context.functions[id];
            const auto& signature = context.types[fn.signature];
            out << "<article id=\"function-" << id << "\"><h3>";
            Text(out, FunctionName(context, id));
            out << " · #" << id << "</h3><p>";
            TypeLink(out, context, fn.signature);
            out << " · ";
            SiteLink(out, fn.declaration, tree);
            if (fn.receiverBase) {
                out << " · ";
                TypeLink(out, context, fn.receiverBase);
            }
            if (!signature.typeParameters.empty()) {
                out << "<br>Параметры типов ";
                TypeList(out, context, signature.typeParameters);
            }
            out << "</p>";
            if (signature.parameters.empty() && signature.results.empty() && !fn.receiver.declaration.node) {
                out << "<p class=\"muted\">Без параметров и результатов.</p></article>";
                continue;
            }
            StartTable(out, {"Роль", "Имя", "Тип", "Позиция"});
            auto row = [&](std::string_view role, std::size_t index, const Parameter& parameter) {
                out << "<tr><td>" << role;
                if (index) out << ' ' << index;
                out << "</td><td>";
                if (parameter.symbol) Ref(out, "symbol-", parameter.symbol, parameter.name);
                else Text(out, parameter.name.empty() ? "—" : parameter.name);
                out << "</td><td>";
                if (parameter.variadic) out << "...";
                TypeLink(out, context, parameter.type);
                out << "</td><td>";
                SiteLink(out, parameter.declaration, tree);
                out << "</td></tr>\n";
            };
            if (fn.receiver.declaration.node) row("Receiver", 0, fn.receiver);
            for (std::size_t i = 0; i < signature.parameters.size(); ++i) row("Parameter", i + 1, signature.parameters[i]);
            for (std::size_t i = 0; i < signature.results.size(); ++i) row("Result", i + 1, signature.results[i]);
            EndTable(out);
            out << "</article>";
        }
    }

    void Locals(std::ostream& out, const Context& context, std::string_view tree) {
        bool any = false;
        std::vector<std::vector<SymbolId>> locals(context.functions.size());
        for (SymbolId id = 1; id < context.symbols.size(); ++id) {
            const auto& symbol = context.symbols[id];
            const auto& scope = context.scopes[symbol.scope];
            if (!scope.function || scope.kind == ScopeKind::Signature) continue;
            switch (symbol.kind) {
                case SymbolKind::Variable: case SymbolKind::Parameter: case SymbolKind::Result: case SymbolKind::Receiver:
                    locals[scope.function].push_back(id);
                    break;
                default: break;
            }
        }
        for (FunctionId fn = 1; fn < locals.size(); ++fn) {
            if (locals[fn].empty()) continue;
            any = true;
            out << "<h3>";
            Ref(out, "function-", fn, FunctionName(context, fn));
            out << "</h3>";
            StartTable(out, {"Имя", "Категория", "Тип", "Область", "Позиция"});
            for (const auto id : locals[fn]) {
                const auto& symbol = context.symbols[id];
                out << "<tr><td>";
                Ref(out, "symbol-", id, symbol.name);
                out << "</td><td>" << Name(symbol.kind) << "</td><td>";
                TypeLink(out, context, symbol.type);
                out << "</td><td>";
                Ref(out, "scope-", symbol.scope, Name(context.scopes[symbol.scope].kind));
                out << "</td><td>";
                SiteLink(out, symbol.declaration, tree);
                out << "</td></tr>\n";
            }
            EndTable(out);
        }
        if (!any) out << "<p class=\"muted\">Нет локальных переменных и параметров.</p>";
    }

    void Constants(std::ostream& out, const Context& context, std::string_view source, std::string_view tree) {
        if (context.constants.empty()) {
            out << "<p class=\"muted\">Нет именованных констант.</p>";
            return;
        }
        StartTable(out, {"Имя", "Тип", "Вид", "Значение", "Объявление"});
        for (const auto& constant : context.constants) {
            const auto& symbol = context.symbols[constant.symbol];
            out << "<tr><td>";
            Ref(out, "symbol-", constant.symbol, symbol.name);
            out << "</td><td>";
            TypeLink(out, context, symbol.type);
            out << "</td><td>" << Name(constant.value.kind) << "</td><td><code>";
            if (!constant.value.known) out << "unresolved";
            else if (constant.value.kind == ValueKind::String) Text(out, Quoted(constant.value.value));
            else Text(out, constant.value.value);
            out << "</code></td><td><code>";
            const auto range = constant.specification.range;
            if (range.begin <= range.end && range.end <= source.size()) Text(out, source.substr(range.begin, range.end - range.begin));
            out << "</code><br>";
            SiteLink(out, constant.specification, tree);
            if (constant.expression.node && constant.expression.range.begin < range.begin) {
                out << " · выражение из предыдущей спецификации ";
                SiteLink(out, constant.expression, tree);
            }
            out << "</td></tr>\n";
        }
        EndTable(out);
    }

    void Diagnostics(std::ostream& out, const Context& context, std::string_view tree) {
        if (context.diagnostics.empty()) {
            out << "<p class=\"muted\">В выполненных проверках замечаний нет.</p>";
            return;
        }
        StartTable(out, {"Состояние", "Позиция", "Сообщение"});
        for (const auto& diagnostic : context.diagnostics) {
            const bool error = diagnostic.severity == Severity::Error;
            out << "<tr><td class=\"" << (error ? "error" : "pending") << "\">"
                << (error ? "Ошибка" : "Отложено") << "</td><td>";
            SiteLink(out, diagnostic.site, tree);
            out << "</td><td>";
            Text(out, diagnostic.message);
            out << "</td></tr>\n";
        }
        EndTable(out);
    }

    void References(std::ostream& out, const Context& context, std::string_view tree) {
        bool any = false;
        for (std::size_t id = 1; id < context.nodes.size(); ++id) {
            const auto& info = context.nodes[id];
            if (info.role == ReferenceKind::Declaration || (!info.symbol && !info.type && !info.scope)) continue;
            if (!any) StartTable(out, {"Узел", "Роль", "Символ", "Тип", "Область"});
            any = true;
            out << "<tr><td>";
            SiteLink(out, {1, id, {}}, tree, false);
            out << "</td><td>" << Name(info.role) << "</td><td>";
            Ref(out, "symbol-", info.symbol, info.symbol ? context.symbols[info.symbol].name : "");
            out << "</td><td>";
            TypeLink(out, context, info.type);
            out << "</td><td>";
            Ref(out, "scope-", info.scope);
            out << "</td></tr>\n";
        }
        if (any) EndTable(out);
        else out << "<p class=\"muted\">Нет ссылок из AST.</p>";
    }

    std::string_view StatusLabel(Status status) {
        switch (status) {
            case Status::Checked: return "Проверено в рамках этапа";
            case Status::Incomplete: return "Часть проверок отложена";
            case Status::Error: return "Обнаружены ошибки";
            case Status::NotAnalyzed: return "Семантический анализ не запущен";
        }
        return {};
    }
}

void Semantic::WriteTables(std::ostream& out, const Context& context, std::string_view source,
                           std::string_view treeLink) {
    const auto tree = LocalUrl(treeLink);
    const auto status = context.Result();
    const auto symbols = std::count_if(context.symbols.begin() + 1, context.symbols.end(),
                                       [](const Symbol& symbol) { return symbol.declaration.file != 0; });
    const auto types = std::count_if(context.types.begin() + 1, context.types.end(),
                                     [](const Type& type) { return type.declaration.file != 0; });
    out << R"HTML(<!doctype html>
<html lang="ru">
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Семантические таблицы Go</title>
<style>
:root { color-scheme:light dark; --line:light-dark(#cbd5e1,#3b4655); --panel:light-dark(#f4f7fb,#17202c); }
body { margin:auto; max-width:78rem; padding:1.5rem 1.2rem 4rem; font:15px/1.5 Inter,system-ui,sans-serif; background:Canvas; color:CanvasText; }
h1 { margin:.5rem 0; font-size:clamp(1.55rem,4vw,2.35rem); }
h2 { margin:2rem 0 .55rem; font-size:1.35rem; }
h3 { font-size:1rem; }
nav { display:flex; flex-wrap:wrap; gap:.45rem 1rem; margin:1rem 0; }
.summary { background:var(--panel); border:1px solid var(--line); border-radius:.5rem; padding:.75rem; }
.table { overflow:auto; }
table { width:100%; border-collapse:collapse; }
th,td { text-align:left; border-bottom:1px solid var(--line); padding:.45rem .55rem; vertical-align:top; overflow-wrap:anywhere; }
code { white-space:pre-wrap; overflow-wrap:anywhere; }
tr:target, article:target { background:var(--panel); }
.error { color:light-dark(#9b2c24,#ffb0a8); }
.pending { color:light-dark(#805407,#f2cb82); }
.muted,small { color:GrayText; }
details { margin:.7rem 0; }
</style>
)HTML";
    out << "<main data-status=\"" << Name(status) << "\" data-symbols=\"" << symbols
        << "\" data-scopes=\"" << context.scopes.size() - 1 << "\" data-types=\"" << types
        << "\" data-functions=\"" << context.functions.size() - 1 << "\">\n"
        << "<h1>Семантические таблицы Go</h1><p>";
    if (!context.files.empty()) Text(out, context.files.front());
    if (!context.package.empty()) {
        out << " · пакет <code>";
        Text(out, context.package);
        out << "</code>";
    }
    if (!tree.empty()) out << " · <a href=\"" << tree << "\">Открыть AST</a>";
    out << "</p><p class=\"summary\"><strong>" << StatusLabel(status) << "</strong> · "
        << symbols << " символов · " << context.scopes.size() - 1 << " областей · "
        << types << " типов · " << context.functions.size() - 1 << " функций и методов</p>\n";
    out << R"HTML(<nav aria-label="Разделы">
<a href="#diagnostics">Диагностика</a><a href="#symbols">Символы</a><a href="#scopes">Области</a>
<a href="#types">Типы</a><a href="#members">Поля и методы</a><a href="#functions">Функции</a>
<a href="#locals">Локальные переменные</a><a href="#constants">Константы</a><a href="#references">Связи с AST</a>
</nav>
<h2 id="diagnostics">Диагностика</h2>
)HTML";
    Diagnostics(out, context, tree);
    out << "<h2 id=\"symbols\">Символы</h2>\n";
    Symbols(out, context, tree, false);
    if (context.analyzed) {
        out << "<details id=\"universe-symbols\"><summary>Предопределённые имена</summary>";
        Symbols(out, context, tree, true);
        out << "</details>";
    }
    out << "<h2 id=\"scopes\">Области видимости</h2>\n";
    Scopes(out, context, tree);
    out << "<h2 id=\"types\">Типы</h2>\n";
    Types(out, context, tree, false);
    if (context.analyzed) {
        out << "<details><summary>Предопределённые и нетипизированные типы</summary>";
        Types(out, context, tree, true);
        out << "</details>";
    }
    out << "<h2 id=\"members\">Поля и методы</h2>\n";
    Members(out, context, tree);
    out << "<h2 id=\"functions\">Функции и методы</h2>\n";
    FunctionTables(out, context, tree);
    out << "<h2 id=\"locals\">Локальные переменные и параметры</h2>\n";
    Locals(out, context, tree);
    out << "<h2 id=\"constants\">Константы</h2>\n";
    Constants(out, context, source, tree);
    out << "<h2 id=\"references\">Связи с AST</h2>\n";
    References(out, context, tree);
    out << "</main></html>\n";
}
