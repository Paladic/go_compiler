param([string]$ParserPath)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path $PSScriptRoot -Parent
if (!$ParserPath) { $ParserPath = Join-Path $projectRoot 'build/parser.exe' }
$ParserPath = [IO.Path]::GetFullPath($ParserPath)
if (!(Test-Path -LiteralPath $ParserPath -PathType Leaf)) { throw 'Build the parser first: ./build.ps1' }
. (Join-Path $projectRoot 'tools/Invoke-NativeTool.ps1')

$manifest = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'manifest.json') -Raw -Encoding UTF8 | ConvertFrom-Json
$results = foreach ($testCase in $manifest) {
    $sourcePath = Join-Path $PSScriptRoot $testCase.file
    $result = Invoke-Tool $ParserPath @($sourcePath, '--check')
    $stage = if ($testCase.stage) { $testCase.stage } else { 'syntax' }
    $expectsSyntaxAcceptance = $testCase.valid -or $stage -eq 'ast'
    $passed = if ($expectsSyntaxAcceptance) {
        $result.ExitCode -eq 0 -and [string]::IsNullOrEmpty($result.StandardError)
    } else {
        $result.ExitCode -eq 1 -and $result.StandardError.StartsWith($sourcePath + ':')
    }
    if (!$passed) {
        Write-Host "FAIL $($testCase.file): exit $($result.ExitCode) $($result.StandardError)" -ForegroundColor Red
    }
    [pscustomobject]@{ file=$testCase.file; stage=$stage; parserPassed=$passed; error=$result.StandardError }
}

$failed = @($results | Where-Object { !$_.parserPassed }).Count
$syntax = @($results | Where-Object stage -eq syntax)
$pendingAst = @($results | Where-Object stage -eq ast).Count
$pendingSemantic = @($results | Where-Object stage -eq semantic).Count
$report = [pscustomobject]@{
    corpusTotal=$manifest.Count
    failed=$failed
    pendingAst=$pendingAst
    pendingSemantic=$pendingSemantic
    results=$results
}
$utf8 = New-Object Text.UTF8Encoding($false)
[IO.File]::WriteAllText((Join-Path $projectRoot 'build/parser-report.json'), ($report | ConvertTo-Json -Depth 6), $utf8)
Write-Host "Syntax tests: $(@($syntax | Where-Object parserPassed).Count) / $($syntax.Count)"
Write-Host "Deferred validation: $pendingAst AST, $pendingSemantic semantic (parser acceptance checked)"
if ($failed) { exit 1 }
exit 0
