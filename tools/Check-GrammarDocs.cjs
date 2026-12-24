// Запуск из любого каталога после build.ps1.
const fs = require('node:fs');
const path = require('node:path');
const { spawnSync } = require('node:child_process');
const { parserExecutable } = require('./ParserExecutable.cjs');
const root = path.resolve(__dirname, '..');
const html = fs.readFileSync(path.join(root, 'docs/GRAMMAR_EXPLAINED.html'), 'utf8');
const book = JSON.parse(html.match(/<script type="application\/json" id="book">([\s\S]*?)<\/script>/)[1]);
const grammar = fs.readFileSync(path.join(root, 'parser/parser.y'), 'utf8').replace(/\r/g, '');
const rules = [...grammar.matchAll(/^(\w+): ([\s\S]*?)\n    ;/gm)];
const traceCache = new Map();
function trace(source, project) {
    if (project) {
        const run = spawnSync(parserExecutable(), ["--trace", "--project", path.join(root, project)], {encoding:"utf8"});
        if (run.error) throw run.error;
        if (run.status !== 0) throw Error(run.stderr);
        return run.stderr;
    }
    if (!traceCache.has(source)) {
        const run = spawnSync(parserExecutable(), ['--trace', '-'], {input: source+'\n', encoding:'utf8'});
        if (run.error) throw run.error;
        if (run.status !== 0) throw Error(source+'\n'+run.stderr);
        traceCache.set(source, run.stderr);
    }
    return traceCache.get(source);
}
const ids = new Set();
let count = 0;
if (rules.length !== book.length) throw Error('Количество правил изменилось');
for (const [index, match] of rules.entries()) {
    const rule = book[index];
    const line = grammar.slice(0, match.index).split('\n').length;
    const alternatives = match[2].split('\n    | ');
    if (ids.has(rule.n) || rule.n !== match[1] || rule.line !== line || rule.code !== match[0] || alternatives.length !== rule.alts.length)
        throw Error('Обновите справочник: '+match[1]);
    ids.add(rule.n);
    rule.alts.forEach((alt, i) => {
        if (alt.project && fs.readFileSync(path.join(root, alt.project), "utf8").replace(/\r/g, "") !== alt.source) throw Error(alt.project);
        if (alt.rhs !== alternatives[i] || !alt.desc || !alt.source || !trace(alt.source, alt.project).includes('(line '+(line+i)+'):'))
            throw Error(rule.n+' → '+alt.rhs+'\n'+alt.source);
        count++;
    });
}
console.log(book.length+' правил, '+count+' альтернатив: текст, строки и свёртки подтверждены.');
const lesson = JSON.parse(html.match(/<script type="application\/json" id="lab">([\s\S]*?)<\/script>/)[1]);
const events = trace(lesson.source).split(/\r?\n/).filter(line => /^(Shifting token|Reducing stack by rule)/.test(line));
if (JSON.stringify(events) !== JSON.stringify(lesson.trace)) throw Error('Трассировка учебной программы устарела');
for (const [source, expected] of [
    ['a + b * c', ['*', '+']], ['a || b && c', ['&&', '||']],
    ['a << b + c', ['<<', '+']], ['a & b == c', ['&', '==']], ['a - b + c', ['-', '+']]
]) {
    const lines = grammar.split('\n');
    const order = [...trace('package p; var x = '+source).matchAll(/Reducing stack by rule \d+ \(line (\d+)\)/g)]
        .map(m => lines[Number(m[1])-1].match(/\| expression "(.*?)" expression/))
        .filter(Boolean).map(m => m[1]);
    if (JSON.stringify(order) !== JSON.stringify(expected)) throw Error('Порядок операций в '+source);
}
console.log('Трассировка программы и пять примеров группировки подтверждены.');

// Отложенные проверки также должны соответствовать примерам на HTML-странице.
const boundaries = JSON.parse(html.match(/<script type="application\/json" id="boundaries">([\s\S]*?)<\/script>/)[1]);
const testCases = JSON.parse(fs.readFileSync(path.join(root, 'tests/boundary-cases.json'), 'utf8'));
if (JSON.stringify(boundaries) !== JSON.stringify(testCases)) throw Error('Примеры границ парсера в HTML устарели');
console.log(testCases.length+' примеров ограничений синхронизированы с HTML.');

// Часть якорей создаётся при рендеринге карточек из book.
const anchors = new Set(ids);
for (const [, id] of html.matchAll(/<[^<>]+?\sid="([\w-]+)"[^<>]*>/g)) {
    if (anchors.has(id)) throw Error("Повторяется якорь "+id);
    anchors.add(id);
}
for (const [, id] of html.matchAll(/href="#([\w-]+)"/g)) {
    if (!anchors.has(id)) throw Error("Отсутствует якорь "+id);
}
for (const item of testCases) {
    for (const name of item.rules) if (!ids.has(name)) throw Error(item.id+": "+name);
}
for (const r of book) {
    if (!r.purpose || !r.alts.every(a=>a.desc.trim() && a.source.trim())) throw Error(r.n);
}
console.log("Якоря и ссылки на правила проверены.");
