param([switch]$DebugBuild, [switch]$Test)
$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    $bison = Get-Command win_bison,bison -ErrorAction SilentlyContinue | Select-Object -First 1
    $flex = Get-Command win_flex,flex -ErrorAction SilentlyContinue | Select-Object -First 1
    if (!$bison -or !$flex) { throw 'Flex/Bison commands were not found in PATH.' }

    New-Item -ItemType Directory -Path build/generated -Force | Out-Null
    & $bison.Source -Wall -Wcounterexamples -v --report=state,solved -Werror=conflicts-sr -Werror=conflicts-rr -d -o build/generated/parser.tab.cpp parser/parser.y
    if ($LASTEXITCODE -ne 0) { throw 'Bison failed.' }
    & $flex.Source -o build/generated/scanner.cpp lexer/lexer.l
    if ($LASTEXITCODE -ne 0) { throw 'Flex failed.' }

    $sources = @(
        'parser/main.cpp',
        'parser/Parser.cpp',
        'build/generated/parser.tab.cpp',
        'build/generated/scanner.cpp',
        'lexer/LexerSupport.cpp'
    )

    $flags = @('-std=c++17','-Wall','-Wextra','-static','-Iparser','-Ilexer','-Ibuild/generated')
    if ($DebugBuild) { $flags += @('-O0','-g') } else { $flags += '-O2' }
    & g++ @flags @sources -lshell32 '-Wl,--stack,16777216' -o build/parser.exe
    if ($LASTEXITCODE -ne 0) { throw 'C++ compilation failed.' }
    Write-Host 'Built build/parser.exe'
    if ($Test) {
        $previousParser = $env:PARSER_EXECUTABLE
        try {
            $env:PARSER_EXECUTABLE = (Resolve-Path './build/parser.exe').Path
            & ./tests/Test-Subset.ps1 -ParserPath $env:PARSER_EXECUTABLE
            foreach ($suite in 'Check-Project', 'Check-Boundaries', 'Check-GrammarDocs') {
                & node "./tools/$suite.cjs"
                if ($LASTEXITCODE -ne 0) { throw "$suite failed." }
            }
        } finally {
            $env:PARSER_EXECUTABLE = $previousParser
        }
    }
} finally {
    Pop-Location
}
