# Builds everything: sec into build\, and the composer into editors\composer\build\.
# Each has its own build script, which this runs. Finds Visual Studio by itself when cl is
# not on PATH.
#   .\build-all.ps1            release
#   .\build-all.ps1 debug      both unoptimized
#   .\build-all.ps1 pull       git pull first, then release
# ASCII only: Windows PowerShell 5.1 reads a BOM-less .ps1 as cp1252.
param( [ValidateSet( 'release', 'debug', 'pull' )][string]$Target = 'release' )
$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    if ( $Target -eq 'pull' ) {
        & git pull --ff-only
        if ( $LASTEXITCODE ) { exit 1 }
        $Target = 'release'
    }
    if ( -not ( Get-Command cl -ErrorAction SilentlyContinue ) ) {
        $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
        $vs = if ( Test-Path $vswhere ) { & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath }
        if ( -not $vs ) { Write-Host 'build-all: no Visual Studio C++ tools found'; exit 2 }
        & cmd /c "call ""$vs\VC\Auxiliary\Build\vcvars64.bat"" >nul 2>&1 && set" | ForEach-Object {
            if ( $_ -match '^([^=]+)=(.*)$' ) { Set-Item -Path "env:$( $Matches[1] )" -Value $Matches[2] }
        }
    }
    & "$PSScriptRoot\build.bat" $Target
    $sec = $LASTEXITCODE
    & "$PSScriptRoot\editors\composer\build.ps1" $Target
    $composer = $LASTEXITCODE
    if ( $sec )      { Write-Host 'build-all: sec FAILED' }
    if ( $composer ) { Write-Host 'build-all: the composer FAILED' }
    if ( $sec -or $composer ) { exit 1 }
    Write-Host 'build-all: done'
}
finally { Pop-Location }
