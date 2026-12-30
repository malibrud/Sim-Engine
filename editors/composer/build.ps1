# Builds the composer into build\. Finds Visual Studio by itself when cl is not on PATH.
#   .\build.ps1            optimized, with symbols
#   .\build.ps1 debug      unoptimized, runtime checks
#   .\build.ps1 test       builds and runs the tests
#   .\build.ps1 run FILE   builds, then opens FILE
param( [string]$Target = 'release', [Parameter( ValueFromRemainingArguments )][string[]]$Rest )
$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    if ( -not ( Get-Command cl -ErrorAction SilentlyContinue ) ) {
        $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
        $vs = if ( Test-Path $vswhere ) { & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath }
        if ( -not $vs ) { Write-Host 'build: no Visual Studio C++ tools found'; exit 2 }
        & cmd /c "call ""$vs\VC\Auxiliary\Build\vcvars64.bat"" >nul 2>&1 && set" | ForEach-Object {
            if ( $_ -match '^([^=]+)=(.*)$' ) { Set-Item -Path "env:$( $Matches[1] )" -Value $Matches[2] }
        }
    }
    New-Item -ItemType Directory -Force build | Out-Null
    $flags = '/nologo', '/std:c++17', '/EHsc', '/W4', '/permissive-', '/utf-8', '/bigobj', '/Zi', '/D_CRT_SECURE_NO_WARNINGS', '/DUNICODE'
    $exe = 'composer'
    $system = 'WINDOWS'
    switch ( $Target ) {
        'debug' { $flags += '/Od', '/RTC1', '/MDd'; $exe = 'composer.debug' }
        'test'  { $flags += '/O2', '/MD', '/DCOMPOSER_TESTS'; $exe = 'composer.test'; $system = 'CONSOLE' }
        default { $flags += '/O2', '/MD', '/DNDEBUG' }
    }
    $libs = 'user32.lib', 'gdi32.lib', 'shell32.lib', 'comdlg32.lib', 'ole32.lib', 'dwmapi.lib', 'd3d11.lib', 'dxgi.lib', 'd3dcompiler.lib'
    # sec's part again only when something of it is newer, and then beside the composer's own.
    # /Z7 keeps the symbols in the .obj, so that the two compilers need not share a file.
    $flags = $flags -replace '^/Zi$', '/Z7'
    New-Item -ItemType Directory -Force "build\$exe" | Out-Null
    $engine = "build\$exe\engine.obj"
    $newest = Get-ChildItem ..\..\src, code\engine.cpp, build.ps1 -File | Sort-Object LastWriteTime | Select-Object -Last 1
    $sources = @( 'code\all.cpp' )
    if ( ( Test-Path $engine ) -and ( Get-Item $engine ).LastWriteTime -gt $newest.LastWriteTime ) { $link = @( $engine ) } else { $sources += 'code\engine.cpp'; $link = @() }
    & cl @flags /MP "/Fobuild\$exe\" "/Febuild\$exe.new.exe" @sources @link /link /DEBUG /INCREMENTAL:NO "/PDB:build\$exe.pdb" "/SUBSYSTEM:$system" /ENTRY:mainCRTStartup @libs
    # Built under another name and swapped in, so a failed build leaves the last good one.
    if ( $LASTEXITCODE ) { Write-Host 'build: FAILED'; exit 1 }
    # Windows will not overwrite a program that is running, but it will rename one. So a copy
    # that is open keeps running, and the new build takes its place.
    Get-ChildItem build -Filter '*.old.exe' | Remove-Item -Force -ErrorAction SilentlyContinue
    if ( Test-Path "build\$exe.exe" ) {
        try { Remove-Item "build\$exe.exe" -Force -ErrorAction Stop }
        catch { Rename-Item "build\$exe.exe" "$exe.$( Get-Date -Format HHmmssfff ).old.exe" }
    }
    Rename-Item "build\$exe.new.exe" "$exe.exe"
    Write-Host "build: build\$exe.exe"
    if ( $Target -eq 'test' ) {
        # The model and the parts with the mouse, at the same time.
        $root = ( Resolve-Path "$PSScriptRoot\..\.." ).Path
        $parts = foreach ( $part in 'program', 'editing', 'wiring', 'blocks', 'groups', 'edge', 'simulate', 'export' ) {
            $p = Start-Process ".\build\$exe.exe" "`"$root`"", $part -NoNewWindow -PassThru -RedirectStandardOutput "build\$part.log"
            $null = $p.Handle       # or its exit code is not kept
            @{ name = $part; process = $p }
        }
        & ".\build\$exe.exe" $root model
        $failed = $LASTEXITCODE
        foreach ( $p in $parts ) {
            $p.process.WaitForExit()
            Get-Content "build\$( $p.name ).log"
            if ( -not $p.process.ExitCode ) { continue }
            $failed = 1
            if ( -not ( Select-String -Quiet "composer $( $p.name ):" "build\$( $p.name ).log" ) ) { Write-Host "composer $( $p.name ): STOPPED part way, exit $( $p.process.ExitCode )" }
        }
        if ( $failed ) { exit 1 }
        exit 0
    }
    if ( $Target -eq 'run' )  { Pop-Location; & "$PSScriptRoot\build\$exe.exe" @Rest; Push-Location $PSScriptRoot }
}
finally { Pop-Location }
