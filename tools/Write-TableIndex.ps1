function Read-TableSummary {
    param([string]$Report)

    $html = Get-Content -LiteralPath $Report -Raw -Encoding UTF8
    $summary = [regex]::Match($html, '<main data-status="(Checked|Incomplete|Error|NotAnalyzed)" data-symbols="(\d+)" data-scopes="(\d+)" data-types="(\d+)" data-functions="(\d+)">')
    if (!$summary.Success) { throw "Missing semantic summary in $Report" }
    [pscustomobject]@{
        status=$summary.Groups[1].Value
        symbols=[int]$summary.Groups[2].Value
        scopes=[int]$summary.Groups[3].Value
        types=[int]$summary.Groups[4].Value
        functions=[int]$summary.Groups[5].Value
    }
}

function Write-TableIndex {
    param([string]$Path, [array]$Cases)

    $labels = @{
        Checked = 'Проверено в рамках этапа'
        Incomplete = 'Часть проверок отложена'
        Error = 'Обнаружены ошибки'
        NotAnalyzed = 'Разбор отклонён'
    }
    $rows = foreach ($case in ($Cases | Sort-Object file)) {
        $file = [Net.WebUtility]::HtmlEncode($case.file)
        $page = [Net.WebUtility]::HtmlEncode($case.page)
        $summary = $case.summary
        '<tr data-status="{0}"><td><a href="{1}"><code>{2}</code></a></td><td>{3}</td><td>{4}</td><td>{5}</td><td>{6}</td><td>{7}</td><td><a href="../trees/{1}">AST</a></td></tr>' -f $summary.status, $page, $file, $labels[$summary.status], $summary.symbols, $summary.scopes, $summary.types, $summary.functions
    }
    $html = @"
<!doctype html>
<html lang="ru">
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Семантические таблицы тестов Go</title>
<style>
:root { color-scheme: light dark; --line: light-dark(#cbd5e1,#3b4655); }
body { margin:auto; padding:2rem 1.25rem 4rem; max-width:78rem; font:16px/1.5 Inter,system-ui,sans-serif; background:Canvas; color:CanvasText; }
h1 { margin:.6rem 0; font-size:clamp(1.6rem,4vw,2.4rem); }
nav,.filters { display:flex; flex-wrap:wrap; gap:.7rem 1rem; align-items:center; margin:1rem 0; }
input,select { font:inherit; padding:.35rem; max-width:100%; }
.table { overflow:auto; }
table { width:100%; border-collapse:collapse; }
th,td { text-align:left; padding:.45rem .65rem; border-bottom:1px solid var(--line); }
code { overflow-wrap:anywhere; }
</style>
<main>
<nav><a href="../SEMANTIC.html">Описание семантики</a><a href="../trees/index.html">Каталог AST</a></nav>
<h1>Семантические таблицы тестов Go</h1>
<p>Каждая строка ведёт к отчёту по исходному файлу. Счётчики символов и типов исключают предопределённые записи.</p>
<div class="filters">
<label>Имя файла <input type="search" id="query" placeholder="Например, shadowing"></label>
<label>Результат <select id="result-filter">
<option value="">Все</option>
<option value="Checked">Проверено в рамках этапа</option>
<option value="Incomplete">Часть проверок отложена</option>
<option value="Error">Обнаружены ошибки</option>
<option value="NotAnalyzed">Разбор отклонён</option>
</select></label>
<output id="count" aria-live="polite">$($Cases.Count) из $($Cases.Count)</output>
</div>
<div class="table"><table>
<thead><tr><th>Файл и таблицы</th><th>Результат</th><th>Символы</th><th>Области</th><th>Типы</th><th>Функции и методы</th><th>Дерево</th></tr></thead>
<tbody>
$($rows -join [Environment]::NewLine)
</tbody></table></div>
</main>
<script>
const rows = [...document.querySelectorAll("tbody tr")];
const query = document.getElementById("query");
const resultFilter = document.getElementById("result-filter");
function filter() {
  const name = query.value.trim().toLowerCase();
  let count = 0;
  for (const row of rows) {
    row.hidden = !row.cells[0].textContent.toLowerCase().includes(name)
      || (resultFilter.value !== "" && row.dataset.status !== resultFilter.value);
    if (!row.hidden) count++;
  }
  document.getElementById("count").textContent = count + " из " + rows.length;
}
query.addEventListener("input", filter);
resultFilter.addEventListener("change", filter);
</script>
</html>
"@
    [IO.File]::WriteAllText($Path, $html, [Text.UTF8Encoding]::new($false))
}
