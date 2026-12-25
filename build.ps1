param(
    [switch]$Test
)

$ErrorActionPreference = "Stop"
$ProjectRoot = $PSScriptRoot
$SourceDir = Join-Path $ProjectRoot "source"
$BuildDir = Join-Path $ProjectRoot ".build-temp"

$gxxCommand = Get-Command "g++.exe" -ErrorAction SilentlyContinue
$windresCommand = Get-Command "windres.exe" -ErrorAction SilentlyContinue
if (-not $gxxCommand -or -not $windresCommand) {
    throw "g++.exe and windres.exe were not found. Add MinGW64 to PATH first."
}

$gxx = $gxxCommand.Source
$windres = $windresCommand.Source
$gcc = Join-Path (Split-Path -Parent $gxx) "gcc.exe"

New-Item -ItemType Directory -Path $BuildDir -Force | Out-Null
try {
    $resourceObject = Join-Path $BuildDir "app_res.o"
    $shortPathHelper = New-Object -ComObject Scripting.FileSystemObject
    $gccShort = $shortPathHelper.GetFile($gcc).ShortPath

    # windres 2.24 fails when its preprocessor path contains spaces. The 8.3
    # path keeps the same compiler while avoiding that old binutils bug.
    & $windres "--preprocessor=$gccShort" `
        "--preprocessor-arg=-E" `
        "--preprocessor-arg=-xc" `
        "--preprocessor-arg=-DRC_INVOKED" `
        "-I$SourceDir" `
        (Join-Path $SourceDir "app.rc") `
        -O coff -o $resourceObject
    if ($LASTEXITCODE -ne 0) {
        throw "Resource compilation failed."
    }

    $common = @(
        "-std=c++11", "-O2", "-s",
        "-DUNICODE", "-D_UNICODE", "-D_WIN32_WINNT=0x0601",
        "-finput-charset=UTF-8", "-fexec-charset=UTF-8",
        "-I$SourceDir"
    )

    if ($Test) {
        $testExe = Join-Path $BuildDir "test_core.exe"
        & $gxx @common `
            (Join-Path $SourceDir "locator.cpp") `
            (Join-Path $SourceDir "config_history.cpp") `
            (Join-Path $SourceDir "tests\test_core.cpp") `
            -o $testExe `
            -static -static-libgcc -static-libstdc++ `
            -liphlpapi -lws2_32 -ladvapi32 -luser32
        if ($LASTEXITCODE -ne 0) {
            throw "Core test compilation failed."
        }
        & $testExe
        if ($LASTEXITCODE -ne 0) {
            throw "Core tests failed."
        }
    }

    $outputExe = Join-Path $ProjectRoot "MAC_RTSP_Finder.exe"
    & $gxx @common `
        (Join-Path $SourceDir "main.cpp") `
        (Join-Path $SourceDir "locator.cpp") `
        (Join-Path $SourceDir "config_history.cpp") `
        $resourceObject `
        -o $outputExe `
        -mwindows -municode `
        -static -static-libgcc -static-libstdc++ `
        -liphlpapi -lws2_32 -lcomctl32 -lshell32 -ladvapi32 -lgdi32 -luser32
    if ($LASTEXITCODE -ne 0) {
        throw "Application build failed."
    }

    Write-Host "Built $outputExe"
} finally {
    if (Test-Path $BuildDir) {
        Remove-Item -LiteralPath $BuildDir -Recurse -Force
    }
}
