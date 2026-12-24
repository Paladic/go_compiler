const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');
const { parserExecutable, root } = require('./ParserExecutable.cjs');

const directory = fs.mkdtempSync(path.join(os.tmpdir(), 'go-project-'));
const manifest = path.join(directory, 'files.goproj');
const parser = parserExecutable();

function check(project, status, pattern) {
    const run = spawnSync(parser, ['--project', project, '--trace'], {encoding:'utf8', cwd:directory});
    if (run.error) throw run.error;
    assert.equal(run.status, status, run.stderr.slice(-500));
    assert.match(run.stderr, pattern);
    return run.stderr;
}

try {
    const trace = check(path.join(root, 'examples/demo.goproj'), 0, /Shifting token end of file/);
    assert.equal(trace.match(/Shifting token FILE_END/g).length, 3);
    const boundaries = trace.match(/^Shifting token (?:KW_PACKAGE|FILE_END|end of file) /gm);
    assert.deepEqual(boundaries, [
        'Shifting token KW_PACKAGE ', 'Shifting token FILE_END ',
        'Shifting token KW_PACKAGE ', 'Shifting token FILE_END ',
        'Shifting token KW_PACKAGE ', 'Shifting token FILE_END ',
        'Shifting token end of file '
    ]);
    const first = path.join(directory, 'one.go');
    const second = path.join(directory, 'two.go');
    fs.writeFileSync(manifest, '\uFEFF# project\r\none.go\r\ntwo.go');
    fs.writeFileSync(first, 'package a\nvar x = 1 // eof');
    fs.writeFileSync(second, 'package b\nvar y = 2;');
    const tokens = check(manifest, 0, /Shifting token FILE_END/);
    const endings = tokens.match(/^Shifting token (?:;|FILE_END) /gm);
    assert.deepEqual(endings, Array(2).fill(['Shifting token ; ', 'Shifting token ; ', 'Shifting token FILE_END ']).flat());
    fs.writeFileSync(second, '');
    check(manifest, 1, /two\.go:1:1: syntax error, unexpected FILE_END/);
    fs.writeFileSync(second, 'var y = 2');
    check(manifest, 1, /two\.go:1:1: syntax error, unexpected KW_VAR/);
    fs.writeFileSync(second, 'package b\nvar y = }');
    check(manifest, 1, /two\.go:2:9: syntax error/);
    fs.writeFileSync(second, 'package b\nvar y = @');
    check(manifest, 1, /two\.go:2:9: Unknown symbol/);
    fs.writeFileSync(first, 'package a\nfunc f(){');
    check(manifest, 1, /one\.go:2:10: syntax error, unexpected FILE_END/);
    fs.writeFileSync(manifest, 'one.go\n./one.go');
    check(manifest, 2, /duplicate source/);
    fs.writeFileSync(manifest, 'missing.go');
    check(manifest, 2, /expected a Go source file/);
    fs.writeFileSync(manifest, '');
    check(manifest, 2, /empty project/);
    console.log('10 project checks passed.');
} finally {
    for (const name of ['files.goproj', 'one.go', 'two.go']) {
        fs.rmSync(path.join(directory, name), {force:true});
    }
    fs.rmdirSync(directory);
}
