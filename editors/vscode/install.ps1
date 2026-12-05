# Links this folder into VS Code's extensions folder, so VS Code loads the
# grammar straight from the repository. An edit to a grammar shows up after
# "Developer: Reload Window"; there is nothing to build or package.
#
#   .\install.ps1               link and register it (replacing an older version)
#   .\install.ps1 -Uninstall    unregister it and remove the link
#
# The link is a directory junction, which needs no administrator rights.
# Removing it never touches this folder.
#
# WHY IT ALSO EDITS extensions.json. VS Code loads only the extensions listed in
# that file. A folder that appears beside them is listed only if VS Code is
# running at that moment, through a file watcher, and is ignored otherwise. So
# the script adds the entry that watcher would have added: the id, the version
# and the folder's location, with no metadata.
#
# Uninstall here rather than from VS Code's Extensions view: VS Code would
# delete the extension's folder, and that folder is a link into this repository.

param([switch]$Uninstall)

$ErrorActionPreference = 'Stop'

$pkg  = Get-Content (Join-Path $PSScriptRoot 'package.json') -Raw | ConvertFrom-Json
$id   = "$($pkg.publisher).$($pkg.name)"
$dir  = "$id-$($pkg.version)"
$exts = Join-Path $env:USERPROFILE '.vscode\extensions'
$link = Join-Path $exts $dir
$reg  = Join-Path $exts 'extensions.json'

if (-not (Test-Path $exts)) {
    throw "No VS Code extensions folder at $exts. Is VS Code installed for this user?"
}

# --- The registry entry ------------------------------------------------------
# Every entry for this id goes, whatever its version; installing adds one back.
$entries = @()
if (Test-Path $reg) {
    $entries = @((Get-Content $reg -Raw | ConvertFrom-Json) |
                 Where-Object { $_.identifier.id -ne $id })
}
if (-not $Uninstall) {
    # VS Code writes the path as /c:/Users/..., drive letter in lower case.
    $path = '/' + $link.Substring(0, 1).ToLower() + $link.Substring(1).Replace('\', '/')
    $entries += [pscustomobject]@{
        identifier       = [pscustomobject]@{ id = $id }
        version          = $pkg.version
        location         = [pscustomobject]@{ '$mid' = 1; path = $path; scheme = 'file' }
        relativeLocation = $dir
    }
}

# --- The links ---------------------------------------------------------------
# Every link of ours, whatever version it was made for. Only junctions are
# considered, so a real folder of the same name is never removed.
$ours = @(Get-ChildItem $exts -Directory -Filter "$id-*" |
          Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint })
foreach ($old in $ours) {
    if (-not $Uninstall -and $old.FullName -eq $link) { continue }
    # Directory.Delete without recursion removes the junction itself, not
    # what it points at.
    [IO.Directory]::Delete($old.FullName, $false)
    Write-Host "Removed link $($old.Name)"
}

if (-not $Uninstall) {
    if (Test-Path $link) {
        if (-not ((Get-Item $link).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "$link exists and is not a link; remove it by hand first."
        }
        Write-Host "Already linked: $link"
    } else {
        New-Item -ItemType Junction -Path $link -Target $PSScriptRoot | Out-Null
        Write-Host "Linked $link -> $PSScriptRoot"
    }
}

# Written last, so a failure above leaves the registry as it was. UTF-8 with
# no byte-order mark, as VS Code writes it.
$json = ConvertTo-Json -InputObject $entries -Depth 20 -Compress
[IO.File]::WriteAllText($reg, $json, (New-Object Text.UTF8Encoding $false))

if ($Uninstall) {
    Write-Host "Unregistered $id. Reload VS Code windows to drop the grammar."
} else {
    Write-Host "Registered $id $($pkg.version). Restart VS Code, or run ""Developer: Reload Window"", to load it."
}
