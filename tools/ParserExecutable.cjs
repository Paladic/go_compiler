const fs = require('node:fs');
const path = require('node:path');
const root = path.resolve(__dirname, '..');

function parserExecutable() {
    const override = process.env.PARSER_EXECUTABLE;
    const filename = process.platform === 'win32' ? 'parser.exe' : 'parser-linux';
    const executable = override ? path.resolve(override) : path.join(root, 'build', filename);
    if (fs.statSync(executable, {throwIfNoEntry:false})?.isFile()) return executable;
    if (override) throw new Error('Файл PARSER_EXECUTABLE не найден: '+executable);
    const hint = process.platform === 'win32' ? 'Запустите .\\build.ps1.' : 'Соберите build/parser-linux или задайте PARSER_EXECUTABLE.';
    throw new Error('Парсер не найден: '+executable+'. '+hint);
}
module.exports = { parserExecutable, root };
