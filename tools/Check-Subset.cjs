// Портативные синтаксические тесты текущего учебного подмножества Go.
// Запуск: node tools/Check-Subset.cjs
const fs = require('node:fs');
const path = require('node:path');
const {spawnSync} = require('node:child_process');
const {parserExecutable, root} = require('./ParserExecutable.cjs');
const parser = parserExecutable();
const categories = ['accepted','syntax','lexical'];
let count = 0, failed = 0;
for (const category of categories) {
    const folder = path.join(root,'tests/subset',category);
    for (const filename of fs.readdirSync(folder).filter(n=>n.endsWith('.go')).sort()) {
        const run = spawnSync(parser, [path.join(folder,filename),'--check'], {encoding:'utf8'});
        if (run.error) throw run.error;
        const diagnostic = (run.stderr || '').trim();
        const observed = run.status === 0 && !diagnostic ? 'accepted'
            : run.status !== 1 ? 'driver-error'
            : /: syntax error\b/.test(diagnostic) ? 'syntax'
            : /:\d+:\d+: /.test(diagnostic) ? 'lexical' : 'driver-error';
        const ok = observed === category;
        if (!ok) {failed++;console.error('FAIL',category+'/'+filename,'получено',observed,diagnostic)}
        count++;
    }
}
console.log(`${count-failed} / ${count} синтаксических и лексических тестов пройдено.`);
if (failed) process.exitCode = 1;
