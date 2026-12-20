$ErrorActionPreference='Stop'
Push-Location $PSScriptRoot
try {
    cmake -S . -B build -A x64
    if ($LASTEXITCODE) { throw 'Configure failed' }
    cmake --build build --config Release
    if ($LASTEXITCODE) { throw 'Build failed' }
    ctest --test-dir build -C Release --output-on-failure
    if ($LASTEXITCODE) { throw 'Tests failed' }
    New-Item -ItemType Directory dist -Force | Out-Null
    Copy-Item build\Release\PreviewTest.exe dist
    $compiler = @(
        'build\iscc\ISCC.exe'
        "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
        "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe"
        (Get-Command ISCC.exe -ErrorAction SilentlyContinue).Source
    ) | Where-Object { $_ -and (Test-Path -LiteralPath $_) } | Select-Object -First 1
    if (!$compiler) { throw 'Install Inno Setup 6 to package the experimental handler.' }
    & $compiler setup.iss
    if ($LASTEXITCODE) { throw 'Packaging failed' }
    Get-FileHash dist\*.exe
} finally { Pop-Location }
