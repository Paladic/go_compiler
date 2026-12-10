// Отдельная проверка границы между грамматикой, будущим AST и семантикой.
// Запуск: node tools/Check-Boundaries.cjs
const fs = require('node:fs');
const path = require('node:path');
const { spawnSync } = require('node:child_process');
const { parserExecutable, root } = require('./ParserExecutable.cjs');
const cases = JSON.parse(fs.readFileSync(path.join(root, 'tests/boundary-cases.json'), 'utf8'));
const executable = parserExecutable();
const ids = new Set();
let failures = 0;
for (const item of cases) {
    if (ids.has(item.id)) throw new Error('Повторяется ID: '+item.id);
    ids.add(item.id);
    const run = spawnSync(executable, ['-', '--check'], {input:item.source,encoding:'utf8'});
    if (run.error) throw run.error;
    const expectedCode = item.expected === 'accepted' ? 0 : 1;
    const ok = run.status === expectedCode;
    console.log((ok?'OK   ':'FAIL ') + item.id+' — '+item.category+' (код '+run.status+')');
    if (!ok) {
        failures++;
        console.error('Ожидался код '+expectedCode+'; stderr: '+run.stderr);
    }
}
console.log('\n'+(cases.length-failures)+' / '+cases.length+' проверок границ пройдено.');
if (failures) process.exitCode = 1;
