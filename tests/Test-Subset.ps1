param([string]$ParserPath = (Join-Path $PSScriptRoot '../build/parser.exe'))
$ErrorActionPreference = 'Stop'
$parser = (Resolve-Path $ParserPath).Path
. (Join-Path $PSScriptRoot '../tools/Invoke-NativeTool.ps1')

function Test-Source($path, $expected) {
    $result = Invoke-Tool $parser @($path, '--check')
    $diagnostic = $result.StandardError.Trim()
    $actual = if ($result.ExitCode -eq 0 -and !$diagnostic) { 'accepted' }
        elseif ($result.ExitCode -ne 1 -or $diagnostic -notmatch ':\d+:\d+: ') { 'driver error' }
        elseif ($diagnostic -match ': syntax error\b') { 'syntax' }
        else { 'lexical' }
    [pscustomobject]@{file=(Split-Path $path -Leaf); expected=$expected; actual=$actual; passed=($expected -eq $actual); diagnostic=$diagnostic}
}

$results = @(foreach ($expected in 'accepted','syntax','lexical') {
    foreach ($file in Get-ChildItem (Join-Path $PSScriptRoot "subset/$expected/*.go")) {
        Test-Source $file.FullName $expected
    }
})
$stress = Join-Path (Split-Path $parser) 'long-lists.go'
$names = (1..5000 | ForEach-Object { "x$_" }) -join ','
$params = (1..5000 | ForEach-Object { "x$_ int" }) -join ','
$source = "package main`n" + ('import "p";' * 5000) + ('var x int;' * 5000) +
    "var ($('v int;' * 5000));type S struct{$('x int;' * 5000)};" +
    "func f($params){f($names);$('x++;' * 5000)switch x {$('case 0:' * 5000)}}"
[IO.File]::WriteAllText($stress, $source)
$results += Test-Source $stress 'accepted'

$report = Join-Path (Split-Path $parser) 'subset-results.json'
$results | ConvertTo-Json | Set-Content -Encoding UTF8 $report
$failed = @($results | Where-Object { !$_.passed })
if ($failed.Count) {
    $failed | Format-Table -Wrap
    throw "$($failed.Count) subset tests failed. See $report"
}
Write-Host "$($results.Count) subset tests passed. See $report"
