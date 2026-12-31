# -----------------------------------------------------------------------------
#  Test runner.
#
#  Stages 1-2, the parser:
#    tests/ok/*    must parse with no diagnostics; the AST dump is compared to
#                  <name>.expected.
#    tests/err/*   must produce diagnostics; the full diagnostic text is
#                  compared to <name>.expected.
#
#  The VS Code grammar, editors/vscode, is checked for drift against the
#  lexer's keyword table and a list of the contextual words.
#
#  Stages 3-6, the code generator:
#    tests/emit/*.se-sim  are compiled with --emit against the root tests/emit/lib.
#                  A case WITH a <name>.expected must fail, and its diagnostic
#                  text is compared. A case WITHOUT one must emit cleanly.
#                  A case may ALSO carry a <name>.manifest, which is compared
#                  against the emitted <sim>.units.txt. That file is the
#                  configuration schema a settings source is checked against,
#                  so a silent change to it is a silent change to the model's
#                  external contract.
#
#  Then, if `cl` is on PATH, the generated C++ is actually compiled, and the
#  decay model is run and its CSV checked against the closed form. Emitting
#  code that does not compile is the failure mode that matters most here, so
#  the suite spends a compiler invocation on it.
#
#  Then, if WSL has g++ and clang++, tests/linux.sh compiles the same code with
#  both, and runs the few things only Linux executes.
#
#      powershell -File tests\run.ps1            run the suite
#      powershell -File tests\run.ps1 -Update    rewrite the .expected files
#
#  Paths are passed with forward slashes so the recorded output is stable.
#  ASCII only: Windows PowerShell 5.1 reads a BOM-less .ps1 as cp1252, where a
#  UTF-8 em-dash decodes to a smart quote and breaks the parse.
# -----------------------------------------------------------------------------
param([switch]$Update)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$sec  = Join-Path $root 'build\sec.exe'

if (-not (Test-Path $sec)) {
    Write-Host "run.ps1: $sec not found; run build.bat first" -ForegroundColor Red
    exit 2
}

# sec.exe writes UTF-8: it is built with /utf-8, and its diagnostics carry
# section signs and em-dashes. PowerShell decodes a native tool's stdout using
# [Console]::OutputEncoding, which in a normal console is the OEM codepage, so
# without this every non-ASCII byte is mangled on the way in -- and -Update
# then writes the mangling back into the .expected files. This has to happen
# before the first capture below; it is restored after the run.
$utf8 = New-Object System.Text.UTF8Encoding $false
$priorConsole = $null
try {
    $priorConsole = [Console]::OutputEncoding
    [Console]::OutputEncoding = $utf8
} catch {
    $priorConsole = $null
    Write-Host "run.ps1: could not switch the console to UTF-8; non-ASCII output may be mangled" -ForegroundColor Yellow
}
$priorPipe = $OutputEncoding
$OutputEncoding = $utf8

Push-Location $root
$script:pass = 0
$script:fail = 0
$script:updated = 0
$exts = @('.se', '.se-sim')

function Run-Case($relPath, $expectDiagnostics) {
    $expected = [IO.Path]::ChangeExtension((Join-Path $root $relPath), '.expected')

    if ($expectDiagnostics) {
        $actual = (& $sec --no-color $relPath 2>&1 | Out-String)
    } else {
        $actual = (& $sec --no-color --dump-ast $relPath 2>&1 | Out-String)
    }
    $code   = $LASTEXITCODE
    $actual = $actual -replace "`r`n", "`n"

    if ($expectDiagnostics -and $code -eq 0) {
        Write-Host "FAIL $relPath : expected diagnostics, got a clean parse" -ForegroundColor Red
        $script:fail++
        return
    }
    if ((-not $expectDiagnostics) -and $code -ne 0) {
        Write-Host "FAIL $relPath : expected a clean parse, got" -ForegroundColor Red
        Write-Host $actual
        $script:fail++
        return
    }

    if ($Update) {
        Set-Content -Path $expected -Value $actual -NoNewline -Encoding utf8
        Write-Host "update $relPath"
        $script:updated++
        return
    }

    if (-not (Test-Path $expected)) {
        Write-Host "FAIL $relPath : no .expected file (run with -Update)" -ForegroundColor Red
        $script:fail++
        return
    }

    $want = (Get-Content -Raw -Encoding UTF8 $expected) -replace "`r`n", "`n"
    if ($want -eq $actual) {
        Write-Host "ok   $relPath" -ForegroundColor Green
        $script:pass++
        return
    }

    Write-Host "FAIL $relPath : output differs from .expected" -ForegroundColor Red
    $wantLines = $want -split "`n"
    $gotLines  = $actual -split "`n"
    $n = [Math]::Max($wantLines.Count, $gotLines.Count)
    for ($i = 0; $i -lt $n; $i++) {
        $w = if ($i -lt $wantLines.Count) { $wantLines[$i] } else { '<missing>' }
        $g = if ($i -lt $gotLines.Count)  { $gotLines[$i] }  else { '<missing>' }
        if ($w -ne $g) {
            Write-Host ("  line " + ($i + 1) + ":")
            Write-Host ("    want: " + $w) -ForegroundColor DarkGray
            Write-Host ("    got : " + $g) -ForegroundColor Yellow
        }
    }
    $script:fail++
}

foreach ($f in (Get-ChildItem -Path (Join-Path $root 'tests\ok') -File | Sort-Object Name)) {
    if ($exts -contains $f.Extension) { Run-Case "tests/ok/$($f.Name)" $false }
}
foreach ($f in (Get-ChildItem -Path (Join-Path $root 'tests\err') -File | Sort-Object Name)) {
    if ($exts -contains $f.Extension) { Run-Case "tests/err/$($f.Name)" $true }
}

# SPECIFICATION 6.13 -- the stage-3 test errors, which only `sec --test`
# reaches. Every set in Cols.se is wrong in exactly one way; all of them must be
# reported, and nothing may be written. BufTest.se is a node with a buffer
# port, which cannot carry tests at all (SE0363, SPECIFICATION 5.1a).
foreach ($nt in @('Cols', 'BufTest')) {
    $colsOut = Join-Path $root ('build\test\' + $nt.ToLower())
    if (Test-Path $colsOut) { Remove-Item -Recurse -Force $colsOut }
    $colsActual = (& $sec --no-color --no-default-roots --max-errors=0 --test -I 'tests/nodetest/lib' `
                       -o ($colsOut.Replace('\', '/')) "tests/nodetest/lib/nt/$nt.se" 2>&1 |
                   Out-String) -replace "`r`n", "`n"
    $colsCode = $LASTEXITCODE
    $colsExpected = Join-Path $root "tests\nodetest\$nt.expected"
    if ($Update) {
        Set-Content -Path $colsExpected -Value $colsActual -NoNewline -Encoding utf8
        Write-Host "update tests/nodetest/$nt.expected"
        $script:updated++
    } else {
        $colsWant = ''
        if (Test-Path $colsExpected) {
            $colsWant = (Get-Content -Raw -Encoding UTF8 $colsExpected) -replace "`r`n", "`n"
        }
        if ($colsCode -eq 1 -and -not (Test-Path $colsOut) -and $colsWant -eq $colsActual) {
            Write-Host "ok   tests/nodetest/lib/nt/$nt.se : test errors" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL tests/nodetest/lib/nt/$nt.se : test errors, exit " + $colsCode) `
                -ForegroundColor Red
            Write-Host $colsActual
            $script:fail++
        }
    }
}

# The worked example must always parse cleanly.
$exFiles = @('examples/drivetrain/WheelState.se',
             'examples/drivetrain/Wheel.se',
             'examples/drivetrain/TractionController.se',
             'examples/drivetrain/Corner.se',
             'examples/drivetrain/Drivetrain.se-sim',
             'examples/drivetrain/rig.se-sim')
foreach ($f in $exFiles) {
    & $sec --no-color $f | Out-Null
    if ($LASTEXITCODE -eq 0) {
        Write-Host "ok   $f" -ForegroundColor Green
        $script:pass++
    } else {
        Write-Host "FAIL $f : the worked example must parse cleanly" -ForegroundColor Red
        & $sec --no-color $f
        $script:fail++
    }
}

# -----------------------------------------------------------------------------
#  The VS Code grammar, editors/vscode. Checked for drift, not for behaviour:
#  the way it goes wrong is the language gaining a word the grammar never
#  learns. So every reserved word in the lexer's own table, and every
#  contextual word listed below, must appear in some pattern of the three
#  grammars. The JSON must parse, package.json must name each grammar by its
#  real path and scope, and every include must resolve.
#
#  Region boundaries (a body ending at the right brace) are NOT tested here;
#  that needs VS Code's tokenizer. Words the grammar colours by position
#  rather than by name -- annotation names, build
#  platform atoms -- need no entry.
# -----------------------------------------------------------------------------
function Get-GrammarRules($node, $acc) {
    if ($node -is [System.Array]) {
        foreach ($x in $node) { Get-GrammarRules $x $acc }
    } elseif ($node -is [System.Management.Automation.PSCustomObject]) {
        foreach ($p in $node.PSObject.Properties) {
            if ($p.Value -is [string]) {
                if (@('match', 'begin', 'end', 'include') -contains $p.Name) {
                    [void]$acc.Add(@($p.Name, $p.Value))
                }
            } else {
                Get-GrammarRules $p.Value $acc
            }
        }
    }
}

$gDir = Join-Path $root 'editors\vscode'
$gProblems = @()
$gRepos = @{}
$gRules = New-Object System.Collections.ArrayList
$gPkg = $null
try { $gPkg = Get-Content -Raw (Join-Path $gDir 'package.json') | ConvertFrom-Json } catch { $gProblems += "package.json does not parse: $_" }
if ($gPkg) {
    foreach ($g in $gPkg.contributes.grammars) {
        $gPath = Join-Path $gDir $g.path
        if (-not (Test-Path $gPath)) { $gProblems += "package.json names $($g.path), which does not exist"; continue }
        try { $gj = Get-Content -Raw -Encoding UTF8 $gPath | ConvertFrom-Json } catch { $gProblems += "$($g.path) does not parse: $_"; continue }
        if ($gj.scopeName -ne $g.scopeName) { $gProblems += "$($g.path) has scope $($gj.scopeName), package.json says $($g.scopeName)" }
        $names = @{}
        if ($gj.repository) { foreach ($p in $gj.repository.PSObject.Properties) { $names[$p.Name] = $true } }
        $gRepos[$gj.scopeName] = $names
        $mine = New-Object System.Collections.ArrayList
        Get-GrammarRules $gj $mine
        foreach ($r in $mine) { [void]$gRules.Add(@($gj.scopeName, $r[0], $r[1])) }
    }
}
$gIncludes = 0
foreach ($r in $gRules) {
    if ($r[1] -ne 'include') { continue }
    $gIncludes++
    $inc = $r[2]
    if ($inc -eq '$self' -or $inc -eq '$base' -or $inc -eq 'source.cpp') { continue }
    if ($inc.StartsWith('#')) { $scope = $r[0]; $key = $inc.Substring(1) }
    elseif ($inc.Contains('#')) { $scope, $key = $inc.Split('#', 2) }
    else { $gProblems += "$($r[0]) includes $inc, which is not one of ours or source.cpp"; continue }
    if (-not $gRepos[$scope] -or -not $gRepos[$scope][$key]) { $gProblems += "$($r[0]) includes $inc, which does not exist" }
}
if ($gProblems.Count -gt 0) {
    Write-Host "FAIL editors/vscode : $($gProblems[0..([Math]::Min(3, $gProblems.Count) - 1)] -join '; ')" -ForegroundColor Red
    $script:fail++
} else {
    Write-Host "ok   editors/vscode : $($gRepos.Count) grammars parse, $gIncludes includes resolve" -ForegroundColor Green
    $script:pass++
}

# Reserved: whatever the lexer's keyword table holds (src/lexer.cpp).
$gReserved = @([regex]::Matches((Get-Content -Raw (Join-Path $root 'src\lexer.cpp')), '\{"(\w+)",\s*Tok::Kw') |
               ForEach-Object { $_.Groups[1].Value })
# Contextual: recognised by position in the parser, so no table to read.
# Add a word here when the parser learns one.
$gContextual = @(
    'double', 'float', 'int', 'bool',              # SPEC 5.1, scalar type names
    'buffer', 'string',                            # SPEC 5.1a, 5.1b
    'link', 'include_dir', 'define', 'cflag', 'when',   # SPEC 12, build
    'group',                                       # SPEC 6.9.3
    'layout', 'at',                                # SPEC 6.9.4
    'tests', 'set', 'within', 'step',              # SPEC 6.13
    'default',                                     # SPEC 8.3a, `output default()`
    'detach',                                      # SPEC 13.3
    'include', 'record', 'log', 'inputs',          # SPEC 13, a sim's sections
    'root', 'solver', 'duration',                  # SPEC 13.1, `sim.root` and its kin
    'clear', 'file', 'every', 'level', 'levels',   # SPEC 13.5, 13.7, record/log bodies
    'hold',                                        # SPEC 13.8, the inputs body
    'param', 'in', 'out', 'state', 'der', 'prev', 'var'   # SPEC 6.10, 6.4c, accessors
)
# Drop regex escapes such as \b and \s before looking for a word, so `\bclear\b`
# reads as ` clear ` rather than `bclear`.
$gText = (($gRules | Where-Object { $_[1] -ne 'include' } | ForEach-Object { $_[2] }) -join "`n") -replace '\\[A-Za-z]', ' '
$gMissing = @(($gReserved + $gContextual) | Sort-Object -Unique |
              Where-Object { $gText -notmatch ('(?<![A-Za-z_])' + $_ + '(?![A-Za-z_])') })
if ($gReserved.Count -lt 20) {
    Write-Host "FAIL editors/vscode : read only $($gReserved.Count) reserved words from src/lexer.cpp; has its table changed shape?" -ForegroundColor Red
    $script:fail++
} elseif ($gMissing.Count -gt 0) {
    Write-Host "FAIL editors/vscode : the grammar does not know $($gMissing -join ', ')" -ForegroundColor Red
    $script:fail++
} else {
    Write-Host "ok   editors/vscode : grammar knows all $($gReserved.Count) reserved and $($gContextual.Count) contextual words" -ForegroundColor Green
    $script:pass++
}

# -----------------------------------------------------------------------------
#  Stages 3-6: the code generator.
# -----------------------------------------------------------------------------
$emitOut = Join-Path $root 'build\emit'

function Compare-Or-Update($relPath, $actual) {
    Compare-Text $relPath ([IO.Path]::ChangeExtension((Join-Path $root $relPath), '.expected')) $actual
}

# Compares generated text against a recorded file. Split out from
# Compare-Or-Update so the manifest check can name its own expected file
# rather than being forced onto the .expected extension, which already means
# "the diagnostics this case must produce".
function Compare-Text($label, $expected, $actual) {
    if ($Update) {
        Set-Content -Path $expected -Value $actual -NoNewline -Encoding utf8
        Write-Host "update $label"
        $script:updated++
        return
    }
    if (-not (Test-Path $expected)) {
        Write-Host "FAIL $label : no recorded file at $expected" -ForegroundColor Red
        $script:fail++
        return
    }
    $want = (Get-Content -Raw -Encoding UTF8 $expected) -replace "`r`n", "`n"
    if ($want -eq $actual) {
        Write-Host "ok   $label" -ForegroundColor Green
        $script:pass++
        return
    }
    Write-Host "FAIL $label : differs from the recorded file" -ForegroundColor Red
    $wantLines = $want -split "`n"
    $gotLines  = $actual -split "`n"
    $n = [Math]::Max($wantLines.Count, $gotLines.Count)
    for ($i = 0; $i -lt $n; $i++) {
        $w = if ($i -lt $wantLines.Count) { $wantLines[$i] } else { '<missing>' }
        $g = if ($i -lt $gotLines.Count)  { $gotLines[$i] }  else { '<missing>' }
        if ($w -ne $g) {
            Write-Host ("  line " + ($i + 1) + ":")
            Write-Host ("    want: " + $w) -ForegroundColor DarkGray
            Write-Host ("    got : " + $g) -ForegroundColor Yellow
        }
    }
    $script:fail++
}

function Run-Emit($simName) {
    $rel      = "tests/emit/$simName"
    $stem     = [IO.Path]::GetFileNameWithoutExtension($simName)
    $expected = Join-Path $root ("tests\emit\" + $stem + '.expected')
    $outDir   = Join-Path $emitOut $stem
    $wantsError = Test-Path $expected

    if (Test-Path $outDir) { Remove-Item -Recurse -Force $outDir }
    New-Item -ItemType Directory -Force $outDir | Out-Null

    # `stdlib` is a root like any other (sec. 2.1). Every call in this suite
    # passes --no-default-roots and names its roots, so neither the toolchain's
    # stdlib nor a stray se.roots above the checkout can change a result.
    $actual = (& $sec --no-color --no-default-roots --quiet --max-errors=0 --emit `
                      -I stdlib -I tests/emit/lib -o ($outDir -replace '\\', '/') $rel 2>&1 | Out-String)
    $code   = $LASTEXITCODE
    $actual = $actual -replace "`r`n", "`n"

    if ($wantsError) {
        if ($code -eq 0) {
            Write-Host "FAIL $rel : expected diagnostics, got a clean emit" -ForegroundColor Red
            $script:fail++
            return $null
        }
        Compare-Or-Update $rel $actual
        return $null
    }

    if ($code -ne 0) {
        Write-Host "FAIL $rel : expected a clean emit, got" -ForegroundColor Red
        Write-Host $actual
        $script:fail++
        return $null
    }
    Write-Host "ok   $rel" -ForegroundColor Green
    $script:pass++
    return $outDir
}

# The unit manifest is a real generator output, not documentation (SPEC 15.6):
# it is the configuration schema a settings source is checked against, so a
# silent change to it is a silent change to the model's external contract.
# Opt-in per case: drop a <name>.manifest beside the .se-sim and it is compared.
# sec names its outputs for the sim (`sim Drivetrain` -> Drivetrain.units.txt),
# and a case's sim name need not match its file name, so find them by suffix.
function Find-Emitted($outDir, $filter) {
    Get-ChildItem -File -Path $outDir -Filter $filter -ErrorAction SilentlyContinue |
        Select-Object -First 1 -ExpandProperty FullName
}

function Check-Manifest($stem, $outDir) {
    $expected = Join-Path $root ("tests\emit\" + $stem + '.manifest')
    # Opt in strictly by the file existing, so -Update refreshes the cases
    # that asked for a manifest rather than minting one for every case.
    if (-not (Test-Path $expected)) { return }
    $produced = Find-Emitted $outDir '*.units.txt'
    if (-not $produced) {
        Write-Host "FAIL tests/emit/$stem : no <sim>.units.txt was written" -ForegroundColor Red
        $script:fail++
        return
    }
    # -Encoding UTF8 is not optional: sec writes this file BOM-less, and
    # Windows PowerShell 5.1 decodes a BOM-less file as the ANSI codepage, so a
    # bare Get-Content turns every em-dash into mojibake. Both sides would be
    # corrupted identically and still compare equal, which is worse than
    # failing -- it is a test that passes while reading garbage.
    $actual = (Get-Content -Raw -Encoding UTF8 $produced) -replace "`r`n", "`n"
    Compare-Text "tests/emit/$stem.manifest" $expected $actual
}

# The topology diagram (SPEC 15.x). Opt-in the same way the manifest is: drop a
# <name>.topology beside the .se-sim and it is compared.
#
# The lint is not decoration. Mermaid's comment stripper needs at least one
# character after the `%%`, so a BARE `%%` line is not treated as a comment: it
# survives into the parser, concatenates with whatever follows, and the diagram
# fails to render with an error pointing at line 1 that mentions none of this.
# The emitter cannot express one any more, and this is the assertion that it
# stays that way -- a golden-file diff would not catch it being reintroduced
# somewhere new, because the diff would just be accepted on -Update.
#
# The file is markdown with the diagram in a ```mermaid fence, so it renders in
# any markdown preview. The fence is checked here and stripped, and the lint and
# the golden both see the bare diagram -- the goldens are the diagram, not the
# wrapper.
function Check-Topology($stem, $outDir) {
    $produced = Find-Emitted $outDir '*.topology.md'
    if (-not $produced) {
        Write-Host "FAIL tests/emit/$stem : no <sim>.topology.md was written" -ForegroundColor Red
        $script:fail++
        return
    }
    $text = (Get-Content -Raw -Encoding UTF8 $produced) -replace "`r`n", "`n"
    $open = "``````mermaid`n"
    $close = "``````"
    if (-not ($text.StartsWith($open) -and $text.TrimEnd("`n").EndsWith("`n" + $close))) {
        Write-Host ("FAIL tests/emit/$stem.topology : not a single ``````mermaid fence " +
                    "from the first line to the last") -ForegroundColor Red
        $script:fail++
        return
    }
    Write-Host "ok   tests/emit/$stem.topology : fenced as markdown" -ForegroundColor Green
    $script:pass++
    $body = $text.TrimEnd("`n")
    $body = $body.Substring($open.Length, $body.Length - $open.Length - $close.Length)

    $lines = $body -split "`n"
    $bare = @($lines | Where-Object { $_ -eq '%%' })
    if ($bare.Count -gt 0) {
        Write-Host ("FAIL tests/emit/$stem.topology : " + $bare.Count +
                    " bare '%%' line(s); Mermaid will not parse the diagram") -ForegroundColor Red
        $script:fail++
    } else {
        Write-Host "ok   tests/emit/$stem.topology : no bare '%%' lines" -ForegroundColor Green
        $script:pass++
    }

    $expected = Join-Path $root ("tests\emit\" + $stem + '.topology')
    if (-not (Test-Path $expected)) { return }
    # Read above with -Encoding UTF8 for the manifest's reason: sec writes
    # BOM-less UTF-8 and PowerShell 5.1 would otherwise decode it as the ANSI
    # codepage.
    Compare-Text "tests/emit/$stem.topology" $expected $body
}

# The interactive topology page. The page itself is a fixed template, so what
# is checked is the model data pasted into it: the JSON block, which is
# extracted, linted, and compared against an opt-in <name>.topology.json.
# Comparing the whole page would make every template edit churn every golden.
#
# The lint is what a golden cannot be trusted with, because -Update accepts
# whatever was produced: every placeholder is filled, the Graphviz import is
# pinned to an exact version (an unpinned one can change the picture, or break
# it, under a page nobody regenerated), the JSON parses, nothing in it can end
# its <script> element, and every wire names an existing node AND port at both
# ends -- a dangling one would make Graphviz drop the edge without a word.
function Check-TopologyHtml($label, $outDir, $golden) {
    $produced = Find-Emitted $outDir '*.topology.html'
    if (-not $produced) {
        Write-Host "FAIL $label : no <sim>.topology.html was written" -ForegroundColor Red
        $script:fail++
        return
    }
    $html = (Get-Content -Raw -Encoding UTF8 $produced) -replace "`r`n", "`n"
    $problems = @()
    foreach ($ph in @('@NAME@', '@TOPOLOGY@', '@BASE@')) {
        if ($html.Contains($ph)) { $problems += "placeholder $ph left in the page" }
    }
    if ($html -notmatch 'wasm-graphviz@\d+\.\d+\.\d+/') { $problems += 'Graphviz import is not pinned to an exact version' }
    $open = '<script type="application/json" id="topology">'
    $at = $html.IndexOf($open)
    $json = $null
    if ($at -lt 0) {
        $problems += 'no topology JSON block'
    } else {
        $start = $at + $open.Length
        $json = $html.Substring($start, $html.IndexOf('</script>', $start) - $start)
        if ($json.Contains('</')) { $problems += "'</' inside the JSON block" }
        try { $t = $json | ConvertFrom-Json } catch { $problems += "JSON does not parse: $_" }
    }
    if ($t) {
        $nodes = @{}
        foreach ($n in $t.nodes) { $nodes[$n.id] = $n }
        foreach ($e in $t.edges) {
            foreach ($end in @(@($e.from, $e.fromPort, 'outs'), @($e.to, $e.toPort, 'ins'))) {
                $n = $nodes[$end[0]]
                if (-not $n) { $problems += "edge end $($end[0]) is not a node"; continue }
                $ports = switch ($n.kind) {
                    'leaf'  { @($n.($end[2]) | ForEach-Object { $_.name }) }
                    'out'   { if ($end[2] -eq 'ins') { @('in') } else { @() } }
                    default { if ($end[2] -eq 'outs') { @('out') } else { @() } }
                }
                if ($ports -notcontains $end[1]) { $problems += "$($end[0]) has no port $($end[1]) on its $($end[2])" }
            }
        }
        # Every box a leaf or a box sits in must exist, or the page's parent
        # walks (collapse, reveal, the details panel) dereference nothing.
        $clusters = @{}
        foreach ($c in $t.clusters) { $clusters[$c.id] = $c }
        foreach ($c in $t.clusters) {
            if ($c.kind -ne 'composite' -and $c.kind -ne 'group') { $problems += "cluster $($c.id) has kind '$($c.kind)'" }
            if ($c.parent -and -not $clusters[$c.parent]) { $problems += "cluster $($c.id)'s parent $($c.parent) is not a cluster" }
        }
        # A wire's route is how the page draws it into a collapsed composite,
        # so every step must be a port some composite box declares.
        $cports = @{}
        foreach ($c in $t.clusters) {
            foreach ($p in @($c.ins) + @($c.outs)) { if ($p) { $cports["$($c.path).$($p.name)"] = $true } }
        }
        foreach ($e in $t.edges) {
            foreach ($k in @($e.via)) { if ($k -and -not $cports[$k]) { $problems += "wire into $($e.to) passes $k, which no composite declares" } }
        }
        foreach ($n in $t.nodes) {
            if (($n.kind -eq 'leaf' -or $n.kind -eq 'setting') -and $n.cluster -and -not $clusters[$n.cluster]) { $problems += "$($n.kind) $($n.id)'s cluster $($n.cluster) is not a cluster" }
        }
    }
    if ($problems.Count -gt 0) {
        Write-Host "FAIL $label : $($problems[0..([Math]::Min(3, $problems.Count) - 1)] -join '; ')" -ForegroundColor Red
        $script:fail++
        return
    }
    Write-Host "ok   $label : page filled, pinned, wiring consistent" -ForegroundColor Green
    $script:pass++
    if ($golden -and (Test-Path $golden)) { Compare-Text ($label + '.json') $golden $json }
}

$emitDirs = @{}
foreach ($f in (Get-ChildItem -Path (Join-Path $root 'tests\emit') -File -Filter '*.se-sim' |
                Sort-Object Name)) {
    $d = Run-Emit $f.Name
    if ($d) {
        $stem = [IO.Path]::GetFileNameWithoutExtension($f.Name)
        $emitDirs[$stem] = $d
        Check-Manifest $stem $d
        Check-Topology $stem $d
        Check-TopologyHtml "tests/emit/$stem.topology" $d (Join-Path $root ("tests\emit\" + $stem + '.topology.json'))
    }
}

# The worked examples must emit cleanly too. `washout` needs the stdlib on the
# path as well: it is the first example built out of library blocks rather than
# out of nodes it declares itself.
$examples = @(
    @{ name = 'drivetrain'; sim = 'examples/drivetrain/Drivetrain.se-sim'; roots = @('examples') },
    @{ name = 'washout';    sim = 'examples/washout/Washout.se-sim';       roots = @('examples', 'stdlib') },
    # The same washout, DRIVEN: a rectangular pulse into the X axis, recorded
    # at 100 Hz off a 1 kHz step. It is the example that exercises a source, a
    # record block and a log block together, so it has to compile on every run.
    @{ name = 'pulsex';     sim = 'examples/washout/PulseX.se-sim';
       roots = @('examples', 'stdlib') },
    # Three of Reid & Nahon's standard tests, to overlay on the washout repo's
    # golden runs. They share RN85.se-sim, so they also keep an
    # included file with record-field overrides compiling.
    @{ name = 'rn85long';   sim = 'examples/washout/LongitudinalAccel.se-sim';
       roots = @('examples', 'stdlib') },
    @{ name = 'rn85vert';   sim = 'examples/washout/VerticalAccel.se-sim';
       roots = @('examples', 'stdlib') },
    @{ name = 'rn85yaw';    sim = 'examples/washout/YawRate.se-sim';
       roots = @('examples', 'stdlib') },
    # Three of the suite's ground-vehicle maneuvers, the turning ones: the only
    # goldens that move the washout and tilt attitudes at once. Slalom also keeps
    # an example-local leaf source (`SlalomDrive`) compiling.
    @{ name = 'corner';     sim = 'examples/washout/SteadyCornering.se-sim';
       roots = @('examples', 'stdlib') },
    @{ name = 'cornerlr';   sim = 'examples/washout/YawCornerLeftRight.se-sim';
       roots = @('examples', 'stdlib') },
    @{ name = 'slalom';     sim = 'examples/washout/Slalom.se-sim';
       roots = @('examples', 'stdlib') },
    # The seven maneuvers whose vehicle attitude leans gravity, so the only
    # goldens that drive `qin`: the roll doublets, the obstacle, the ditch, the
    # one-sided bump and the two slopes.
    @{ name = 'rolldbl';    sim = 'examples/washout/RollDoublet.se-sim';
       roots = @('examples', 'stdlib') },
    @{ name = 'rolldblsym'; sim = 'examples/washout/RollDoubletSymmetric.se-sim';
       roots = @('examples', 'stdlib') },
    @{ name = 'obstacle';   sim = 'examples/washout/ObstaclePitchHeave.se-sim';
       roots = @('examples', 'stdlib') },
    @{ name = 'ditch';      sim = 'examples/washout/Ditch.se-sim';
       roots = @('examples', 'stdlib') },
    @{ name = 'bump';       sim = 'examples/washout/SingleSideBumpRoll.se-sim';
       roots = @('examples', 'stdlib') },
    @{ name = 'hillside';   sim = 'examples/washout/HillsideSlope.se-sim';
       roots = @('examples', 'stdlib') },
    @{ name = 'hillfwd';    sim = 'examples/washout/HillForwardSlope.se-sim';
       roots = @('examples', 'stdlib') },
    # The surge test with the head a metre above the motion datum: the one
    # case with a nonzero `headPos`, so the lever-arm wiring compiles.
    @{ name = 'rn85head';   sim = 'examples/washout/LongitudinalAccelHead.se-sim';
       roots = @('examples', 'stdlib') },
    # A person's input: joystick, keyboard and mouse nodes over the operating
    # system's own calls, so a different branch of the package compiles on each
    # platform.
    @{ name = 'userinput';  sim = 'examples/user_input/Drive.se-sim'; roots = @('examples') }
)
foreach ($ex in $examples) {
    $exDir = Join-Path $emitOut $ex.name
    if (Test-Path $exDir) { Remove-Item -Recurse -Force $exDir }
    New-Item -ItemType Directory -Force $exDir | Out-Null
    $rootArgs = @()
    foreach ($r in $ex.roots) { $rootArgs += '-I'; $rootArgs += $r }
    & $sec --no-color --no-default-roots --quiet --emit @rootArgs -o ($exDir -replace '\\', '/') $ex.sim
    if ($LASTEXITCODE -eq 0) {
        Write-Host ("ok   " + $ex.sim + " --emit") -ForegroundColor Green
        $script:pass++
        $emitDirs[$ex.name] = $exDir
        # Lint only: the examples are the big, composite-heavy graphs, so they
        # are where a wiring inconsistency would show, but their topology moves
        # too often with the models to be worth a golden.
        Check-TopologyHtml ($ex.sim -replace '\.se-sim$', '.topology') $exDir $null
    } else {
        Write-Host ("FAIL " + $ex.sim + " --emit") -ForegroundColor Red
        $script:fail++
    }
}

# -----------------------------------------------------------------------------
#  Root discovery (SPEC 2.1).
# -----------------------------------------------------------------------------
#  The only cases run WITHOUT --no-default-roots. A throwaway project under
#  build\roots holds ContBq.se-sim two directories below an se.roots that names
#  tests/emit/lib; `se.*` must then come from the toolchain's stdlib, which for
#  build\sec.exe is this checkout's stdlib/.
$rtBase = Join-Path $root 'build\roots'
if (Test-Path $rtBase) { Remove-Item -Recurse -Force $rtBase }
$rtSimDir = Join-Path $rtBase 'proj\a\b'
New-Item -ItemType Directory -Force $rtSimDir | Out-Null
Copy-Item (Join-Path $root 'tests\emit\ContBq.se-sim') $rtSimDir
$rtSim   = (Join-Path $rtSimDir 'ContBq.se-sim') -replace '\\', '/'
$rtOut   = (Join-Path $rtBase 'out') -replace '\\', '/'
$rtRoots = Join-Path $rtBase 'proj\se.roots'

# One claim: sec's exit code, and a fragment its output must contain. Driver
# errors go to stderr, so each record is taken as its plain text.
function Check-Roots($label, $roots, $wantCode, $wantText, [string[]]$extra) {
    $ErrorActionPreference = 'Continue'
    [IO.File]::WriteAllText($rtRoots, $roots)
    $text = (& $sec --no-color --quiet --emit @extra -o $rtOut $rtSim 2>&1 |
             ForEach-Object { "$_" }) -join "`n"
    $code = $LASTEXITCODE
    if ($code -eq $wantCode -and $text.Contains($wantText)) {
        Write-Host "ok   roots: $label" -ForegroundColor Green
        $script:pass++
    } else {
        Write-Host "FAIL roots: $label : expected exit $wantCode and ``$wantText``, got exit $code" `
            -ForegroundColor Red
        Write-Host $text
        $script:fail++
    }
}

$rtLib = "# the emit tests' packages`n../../../tests/emit/lib   # relative to this file`n"
Check-Roots 'se.roots two levels up, stdlib from the toolchain' $rtLib 0 '' @()
Check-Roots '--show-roots names each source' $rtLib 0 'toolchain' @('--show-roots')
Check-Roots '--show-roots names the roots file' $rtLib 0 'se.roots ' @('--show-roots')
Check-Roots '-I stdlib beside the toolchain copy is one root, not SE0305' $rtLib 0 '' @('-I', 'stdlib')
Check-Roots 'a missing directory in se.roots is a driver error' "../../../tests/emit/lib`nnope`n" 2 `
    'se.roots:2: no such directory `nope`' @()
Check-Roots '--no-default-roots reads neither' $rtLib 1 'SE0304' @('--no-default-roots')

#  Frozen projects (SPEC 2.1a). The project's library is a copy of
#  tests/emit/lib that the cases may change and take away: a frozen project
#  must build without it and without the toolchain's stdlib.
$fzProj  = Join-Path $rtBase 'proj'
$fzNodes = Join-Path $rtBase 'nodes'
$fzCopy  = Join-Path $fzProj 'frozen\nodes'
Copy-Item -Recurse (Join-Path $root 'tests\emit\lib') $fzNodes
New-Item -ItemType Directory -Force (Join-Path $fzNodes 'build'), (Join-Path $fzNodes '.git') | Out-Null
[IO.File]::WriteAllText((Join-Path $fzNodes 'build\big.obj'), 'x')
[IO.File]::WriteAllText((Join-Path $fzNodes '.git\config'), 'x')
[IO.File]::WriteAllText((Join-Path $fzNodes 'se.roots'), "nowhere`n")
$fzList = ".`n../nodes   # mine`n"

# One claim about a command on the project: exit code, a fragment of what it
# says, and a condition on what is there afterwards.
function Check-Freeze($label, $wantCode, $wantText, [string[]]$options, [scriptblock]$also = { $true }) {
    $ErrorActionPreference = 'Continue'
    $text = (& $sec --no-color @options 2>&1 | ForEach-Object { "$_" }) -join "`n"
    $code = $LASTEXITCODE
    if ($code -eq $wantCode -and $text.Contains($wantText) -and (& $also)) {
        Write-Host "ok   freeze: $label" -ForegroundColor Green
        $script:pass++
    } else {
        Write-Host "FAIL freeze: $label : expected exit $wantCode and ``$wantText``, got exit $code" `
            -ForegroundColor Red
        Write-Host $text
        $script:fail++
    }
}
$fzEmit = @('--quiet', '--emit', '-o', $rtOut, $rtSim)
$fzFile = Join-Path $fzProj 'se.frozen'
[IO.File]::WriteAllText($rtRoots, $fzList)

Check-Freeze '--version' 0 'sec 0.' @('--version')
Check-Freeze 'not frozen yet' 2 'not frozen' @('--unfreeze', $rtSim)
Check-Freeze 'copies the libraries' 0 'frozen/stdlib from' @('--freeze', $rtSim) {
    (Test-Path "$fzProj\frozen\stdlib\se\math\Sum.se") -and (Test-Path $fzFile) -and
    [IO.File]::ReadAllText($rtRoots) -eq $fzList }
Check-Freeze 'leaves out what is no part of a library' 0 'left out' @('--freeze', $rtSim) {
    -not (Test-Path "$fzCopy\build") -and -not (Test-Path "$fzCopy\.git") -and
    -not (Test-Path "$fzCopy\se.roots") }
Check-Freeze 'the copies are the roots' 0 'se.frozen ' (@('--show-roots') + $fzEmit)
Rename-Item $fzNodes 'nodes.away'
Check-Freeze 'builds with the library gone' 0 '' $fzEmit
Check-Freeze 'cannot freeze again without it' 2 'lists `../nodes`, which is not there' @('--freeze', $rtSim)
Rename-Item (Join-Path $rtBase 'nodes.away') 'nodes'

$fzOne = Get-ChildItem $fzCopy -Recurse -Filter *.se | Select-Object -First 1
$fzWas = [IO.File]::ReadAllText($fzOne.FullName)
[IO.File]::WriteAllText($fzOne.FullName, $fzWas.Replace("`r", '').Replace("`n", "`r`n"))
Check-Freeze 'other line endings are no change' 0 'froze' @('--freeze', $rtSim)
[IO.File]::WriteAllText($fzOne.FullName, $fzWas + "// mine`n")
Check-Freeze 'a changed copy is not replaced' 2 "$($fzOne.Name) was changed" @('--freeze', $rtSim) {
    [IO.File]::ReadAllText($fzOne.FullName).Contains('// mine') }
Check-Freeze 'nor deleted' 2 "$($fzOne.Name) was changed" @('--unfreeze', $rtSim) { Test-Path $fzFile }
Check-Freeze 'unless forced' 0 'froze' @('--freeze', '--force', $rtSim) {
    [IO.File]::ReadAllText($fzOne.FullName) -eq $fzWas }
[IO.File]::WriteAllText($fzFile, [IO.File]::ReadAllText($fzFile).Replace("`nsec ", "`nsec 9."))
Check-Freeze 'another version is a warning' 0 'was frozen with sec 9.' $fzEmit
Check-Freeze 'goes back to the live ones' 0 'live' @('--unfreeze', $rtSim) {
    -not (Test-Path $fzFile) -and -not (Test-Path "$fzProj\frozen") }
Check-Freeze 'which then are the roots' 0 'toolchain' (@('--show-roots') + $fzEmit)
New-Item -ItemType Directory (Join-Path $fzProj 'frozen') | Out-Null
[IO.File]::WriteAllText((Join-Path $fzProj 'frozen\notes.txt'), 'mine')
Check-Freeze 'a folder of that name is not touched' 2 'did not make' @('--freeze', '--force', $rtSim) {
    Test-Path "$fzProj\frozen\notes.txt" }
Remove-Item -Recurse -Force (Join-Path $fzProj 'frozen')
[IO.File]::WriteAllText($rtRoots, "..`n")
Check-Freeze 'a library around the project is refused' 2 'is inside' @('--freeze', $rtSim) {
    -not (Test-Path $fzFile) -and -not (Test-Path "$fzProj\frozen.new") }

# -----------------------------------------------------------------------------
#  Documentation (SPEC 3.2 and 6.14).
# -----------------------------------------------------------------------------
#  tests/doc/lib is a small documented library: `sec --doc` must write it
#  cleanly, and each page is compared with tests/doc/docfix.expected/<page>.
#  tests/doc/err holds one of each doc diagnostic and must fail; its text is
#  compared with tests/doc/err.expected. Both pass --spec explicitly, so the
#  citation checks and links do not depend on where the runner was started.
$docOut = Join-Path $root 'build\doc'

# Every page `sec --doc` wrote into $outDir against $expectedDir, by name. A
# recorded page that was not generated is a failure too: a page that silently
# stops being written is a regression, not a cleanup. -Update rewrites the
# recorded tree from scratch, so a removed page goes with it.
function Check-DocTree($label, $outDir, $expectedDir) {
    $pages = @(Get-ChildItem -File -Path $outDir -Filter '*.md' | Sort-Object Name)
    if ($Update -and (Test-Path $expectedDir)) { Remove-Item -Recurse -Force $expectedDir }
    if ($Update) { New-Item -ItemType Directory -Force $expectedDir | Out-Null }
    foreach ($p in $pages) {
        $actual = (Get-Content -Raw -Encoding UTF8 $p.FullName) -replace "`r`n", "`n"
        Compare-Text "$label/$($p.Name)" (Join-Path $expectedDir $p.Name) $actual
    }
    if (-not $Update -and (Test-Path $expectedDir)) {
        foreach ($r in (Get-ChildItem -File -Path $expectedDir -Filter '*.md')) {
            if (-not ($pages | Where-Object { $_.Name -eq $r.Name })) {
                Write-Host "FAIL $label/$($r.Name) : recorded but no longer generated" `
                    -ForegroundColor Red
                $script:fail++
            }
        }
    }
}

$fixOut = Join-Path $docOut 'docfix'
if (Test-Path $fixOut) { Remove-Item -Recurse -Force $fixOut }
$docText = (& $sec --no-color --quiet --max-errors=0 --doc --spec=SPECIFICATION.md `
                  -o ($fixOut -replace '\\', '/') tests/doc/lib 2>&1 | Out-String)
if ($LASTEXITCODE -ne 0) {
    Write-Host "FAIL tests/doc/lib : expected a clean --doc, got" -ForegroundColor Red
    Write-Host $docText
    $script:fail++
} else {
    Check-DocTree 'tests/doc/docfix' $fixOut (Join-Path $root 'tests\doc\docfix.expected')
}

$docText = (& $sec --no-color --quiet --max-errors=0 --doc --spec=SPECIFICATION.md `
                  -o build/doc/err tests/doc/err 2>&1 | Out-String) -replace "`r`n", "`n"
if ($LASTEXITCODE -ne 1) {
    Write-Host "FAIL tests/doc/err : expected doc diagnostics and exit 1, got $LASTEXITCODE" `
        -ForegroundColor Red
    $script:fail++
} else {
    Compare-Text 'tests/doc/err' (Join-Path $root 'tests\doc\err.expected') $docText
}

# -----------------------------------------------------------------------------
#  The stdlib smoke model.
# -----------------------------------------------------------------------------
#  Every `node` under stdlib/ instantiated exactly once, with every input driven,
#  generated from the directory itself so a new block joins without anyone
#  remembering to add it.
#
#  This exists because a stdlib block that nothing instantiates is compiled by
#  nothing: `Merge2` declared `output(x, y, z)` on two inputs, `Vec3ToVec2` did
#  not match its own filename, `SecondOrderSystem2` declared
#  `node SecondOrderSystem3`, and `Integrator3` collided its instances with its
#  own ports AND merged `U` where the axes carried `U*s`. Four blocks, four
#  faults, none of them reachable by any test. Each was found by being USED for
#  the first time, which is the slowest way there is to find them.
#
#  Every unit parameter binds to `m`; nothing here is numerical, so any
#  dimension serves. A block with a setting that has no default has to be listed
#  in $smokeSettings -- if it is not, the emit fails and says which setting is
#  missing, which is the intended way to notice.
$smokeSkip = @(
    # Unfinished drafts that do not compile today, kept out so the check stays
    # green and the debt stays visible. Delete the entry, not the test, when the
    # block is finished.
    'se.sig.WnZetaToPoly'    # pre-dates the "a unit is a type argument" unification
                            # (b989ec4): still spells `wn (rad/s) double;`, gives
                            # `output(x)` an input its empty `inputs {}` does not
                            # declare, and writes Poly3's fields as a2/a1/a0
                            # where the type calls them c2/c1/c0.
)

$smokeSettings = @{
    'se.sig.ScaleLimit'             = 'limit = 1.0(m);'
    'se.sig.ScaleLimit3'            = 'limit = { 1.0, 1.0, 1.0 };'
    'se.sig.ct.SecondOrderLowpass'  = 'wn = 1.0(rad/s); z = 1.0;'
    'se.sig.ct.SecondOrderLowpass2' = 'wn = 1.0(rad/s); z = 1.0;'
    'se.sig.dt.Butterworth'         = 'fc = 1.0(Hz);'
    'se.kin.QuatLeakyIntegrator'    = 'wc = 0.1(rad/s);'
    'se.sig.ct.LeakyIntegrator3'    = 'wc = 0.1(rad/s);'
    'se.sig.dt.Differentiator'      = 'wc = 1.0(rad/s);'
    'se.sig.ct.Differentiator'      = 'wc = 1.0(rad/s);'
    'se.sig.ct.Differentiator3'     = 'wc = 1.0(rad/s);'
    'se.sig.dt.LowPass2'            = 'wn = 1.0(rad/s);'
    'se.sig.src.Ramp'               = 'slope = 1.0(m/s);'
    # Compiled and linked, never run: running them would bind the ports.
    'se.net.UdpReceiver'            = 'port = 47001;'
    'se.net.UdpSender'              = 'port = 47001;'
    'se.net.UdpClient'              = 'port = 47001;'
    'se.net.UdpServer'              = 'port = 47001;'
    'se.net.TcpClient'              = 'port = 47001;'
    'se.net.TcpServer'              = 'port = 47001;'
}

# Sec. 6.3: an unconnected input is an error, there is no implicit zero, so
# every record-valued port needs a record SOURCE -- and that source has to carry
# the port's unit. `Vec3(rad)` fed from a `Merge3(m)` is an SE0410, not a smoke
# pass, so one merge is made per (width, unit) pair on demand and shared by
# fan-out. Sec. 6.9.2 forbids fan-IN only; fan-out is free.
$smokeSrc = [ordered]@{}

function Get-SmokeVecSource([int]$n, [string]$u) {
    $key = "k${n}_" + ($u -replace '[^A-Za-z0-9]', '_')
    if (-not $smokeSrc.Contains($key)) {
        $ports = if ($n -eq 2) { @('x', 'y') } else { @('x', 'y', 'z') }
        $fan   = ($ports | ForEach-Object { "$key.$_" }) -join ', '
        $smokeSrc[$key] = @(
            "        node ${key}: math.Merge${n}($u) {};",
            "        0.0 --> $fan;")
    }
    return $key
}

# A quaternion source, for the ports whose type is `kin.Quat`. There is no
# `MergeQuat` to reach for and there should not be one -- four loose doubles are
# not a rotation. `QuatExp` of a zero rotation vector is, and it is identity.
function Get-SmokeQuatSource() {
    if (-not $smokeSrc.Contains('kq')) {
        $rv = Get-SmokeVecSource 3 'rad'
        $smokeSrc['kq'] = @(
            "        node kq: se.kin.QuatExp {};",
            "        $rv --> kq.v;")
    }
    return 'kq'
}

# A quaternion RATE source. Nothing in the library builds one out of literals,
# and nothing should: q_dot is not four loose numbers either, it is an attitude
# and a body rate put through the Hamilton product. That block is
# AngRateToQuatRate, so the source for a QuatRate port is the one for a Quat
# port with a rate hung off it.
function Get-SmokeQuatRateSource() {
    if (-not $smokeSrc.Contains('kqd')) {
        $kq = Get-SmokeQuatSource
        $wv = Get-SmokeVecSource 3 'rad/s'
        $smokeSrc['kqd'] = @(
            "        node kqd: se.kin.AngRateToQuatRate {};",
            "        $kq --> kqd.q;",
            "        $wv --> kqd.w;")
    }
    return 'kqd'
}

# A rotation-MATRIX source, for the ports whose type is `kin.Rot`. The same
# argument again: nine loose doubles are not a rotation, and `QuatToRot` is the
# one block in the library that makes one -- it is where the local-to-global
# convention is pinned -- so the source for a `Rot` port is the source for a
# `Quat` port put through it.
function Get-SmokeRotSource() {
    if (-not $smokeSrc.Contains('kr')) {
        $kq = Get-SmokeQuatSource
        $smokeSrc['kr'] = @(
            "        node kr: se.kin.QuatToRot {};",
            "        $kq --> kr.q;")
    }
    return 'kr'
}

# A BUFFER source, for the ports whose type is `buffer` (sec. 5.1a). A literal
# is a number, never bytes, so the source is a node that holds some: a
# UdpReceiver's latest datagram. The smoke model is compiled, never run, so its
# port is never bound.
function Get-SmokeBufSource() {
    if (-not $smokeSrc.Contains('kb')) {
        $smokeSrc['kb'] = @("        node kb: se.net.UdpReceiver { port = 47001; };")
    }
    return 'kb.data'
}

$smokeRoot = Join-Path $emitOut 'stdlib-smoke'
if (Test-Path $smokeRoot) { Remove-Item -Recurse -Force $smokeRoot }
$smokePkg = Join-Path $smokeRoot 'smoke'
New-Item -ItemType Directory -Force $smokePkg | Out-Null

$smokeDecls = New-Object Collections.Generic.List[string]
$smokeWires = New-Object Collections.Generic.List[string]
$smokeCount = 0
foreach ($f in (Get-ChildItem (Join-Path $root 'stdlib') -Recurse -Filter *.se | Sort-Object FullName)) {
    # Comments come off first: a `//` line mentioning `node Foo {` or `inputs {`
    # would otherwise read as a declaration.
    $text = ((Get-Content $f.FullName) -replace '//.*$', '') -join "`n"
    $m = [regex]::Match($text, '(?m)^\s*node\s+(\w+)\s*\{')
    if (-not $m.Success) { continue }          # a `type` file, not a node
    $pkg = [regex]::Match($text, '(?m)^\s*package\s+([\w.]+)\s*;').Groups[1].Value
    $fq  = $pkg + '.' + $m.Groups[1].Value
    if ($smokeSkip -contains $fq) { continue }

    $um = [regex]::Match($text, 'units\s*\{([^}]*)\}')
    $na = 0
    if ($um.Success) { $na = @($um.Groups[1].Value -split ';' | Where-Object { $_.Trim() }).Count }
    $uargs = ''
    if ($na -gt 0) { $uargs = ' (' + ((@('m') * $na) -join ', ') + ')' }

    $ident = 'n_' + $fq.Replace('.', '_')
    $smokeDecls.Add("        node ${ident}: ${fq}${uargs} { " + $smokeSettings[$fq] + " };")

    # The unit parameters this node declares. They bind to `m` at the
    # instantiation above, so a source for an input annotated with them carries
    # the same expression with `m` in their place.
    $uparams = @()
    if ($um.Success) {
        $uparams = @($um.Groups[1].Value -split ';' | ForEach-Object { $_.Trim() } | Where-Object { $_ })
    }

    # A scalar port takes `0.0` whatever its unit -- a bare literal takes the
    # site's. A record port does not have that luxury; see $smokeSrc above.
    $im = [regex]::Match($text, 'inputs\s*\{([^}]*)\}')
    if ($im.Success) {
        foreach ($d in ($im.Groups[1].Value -split ';')) {
            if (-not $d.Trim()) { continue }
            $parts = $d -split ':', 2
            $port  = $parts[0].Trim()
            $src   = '0.0'
            if ($parts[1] -match 'Vec([23])\s*\(\s*([^)]*?)\s*\)') {
                $n = [int]$Matches[1]
                $u = $Matches[2]
                # Substitute inside the expression, not just a bare match:
                # `TranslateAcc` takes `Vec3(U/s^2)`, which must become `m/s^2`.
                foreach ($p in $uparams) { $u = $u -replace "\b$p\b", 'm' }
                $src = Get-SmokeVecSource $n $u
            } elseif ($parts[1] -match 'QuatRate') {
                $src = Get-SmokeQuatRateSource
            } elseif ($parts[1] -match 'Quat') {
                $src = Get-SmokeQuatSource
            } elseif ($parts[1] -match 'Rot') {
                $src = Get-SmokeRotSource
            } elseif ($parts[1] -match '^\s*buffer\b') {
                $src = Get-SmokeBufSource
            }
            $smokeWires.Add("        $src --> ${ident}.${port};")
        }
    }
    $smokeCount++
}

$smokeSe = @"
// GENERATED by tests/run.ps1 -- do not edit, do not commit.
package smoke;

use se.math;
use se.kin;

node Smoke {
    structure {
$(($smokeSrc.Values | ForEach-Object { $_ }) -join "`n")

$($smokeDecls -join "`n")

$($smokeWires -join "`n")
    }
}
"@
$smokeSim = @"
sim Smoke {
    sim.root     = smoke.Smoke;
    sim.step     = 10 (ms);
    sim.solver   = rk4;
    sim.duration = 10 (ms);
}
"@
Set-Content (Join-Path $smokePkg 'Smoke.se')  $smokeSe  -Encoding utf8
Set-Content (Join-Path $smokePkg 'Smoke.se-sim') $smokeSim -Encoding utf8

$smokeOut = Join-Path $smokeRoot 'emit'
$smokeErr = (& $sec --no-color --no-default-roots --quiet --max-errors=0 --emit `
                    -I stdlib -I ($smokeRoot -replace '\\', '/') `
                    -o ($smokeOut -replace '\\', '/') `
                    ((Join-Path $smokePkg 'Smoke.se-sim') -replace '\\', '/') 2>&1 | Out-String)
if ($LASTEXITCODE -eq 0) {
    Write-Host ("ok   stdlib smoke --emit ($smokeCount nodes)") -ForegroundColor Green
    $script:pass++
    $emitDirs['stdlib-smoke'] = $smokeOut
} else {
    Write-Host ("FAIL stdlib smoke --emit ($smokeCount nodes)") -ForegroundColor Red
    Write-Host $smokeErr
    $script:fail++
}


# -----------------------------------------------------------------------------
#  Instances named after the generated code's own identifiers.
# -----------------------------------------------------------------------------
#  SPECIFICATION 6.11 lets an instance be called anything but a reserved word,
#  because the C++ identifier behind it is the generator's to choose (I5). The
#  generator steps around C++'s keywords and around the names it uses itself,
#  and the second list, is_generated_name() in src/model.hpp, is kept by hand.
#  This holds it to the generator. Every identifier in the Sim::Impl part of
#  every model emitted above names an instance here, and the models that holds
#  are compiled by MSVC below and by g++ and clang++ in tests/linux.sh. A name
#  the generator starts to use and the list does not have fails that compile,
#  at the line that uses it.
#
#  Syntax-only (`/Zs`, `-fsyntax-only`), because the models are big: well over
#  a thousand instances, which an optimised build takes many minutes over and
#  a syntax check a few seconds. A clash is a name-lookup error, and a syntax
#  check finds every one of those.
#
#  Two models, because the two lowerings (sec. 15.5a) use different names: one
#  array state makes a model dynamic. The node is a leaf with something in
#  every section, so that every per-leaf name is generated: `<leaf>_next` and
#  `<leaf>_der`, its signals, and each kind of state.
$clashRoot = Join-Path $emitOut 'clash'
if (Test-Path $clashRoot) { Remove-Item -Recurse -Force $clashRoot }
$clashPkg = Join-Path $clashRoot 'clash'
New-Item -ItemType Directory -Force $clashPkg | Out-Null

# The words sec refuses as an instance name: Appendix B's, and the accessors
# a member may not shadow (SE0331).
$clashRefused = @('build', 'continuous', 'declarations', 'derivative', 'discrete',
    'final', 'finite', 'init', 'inputs', 'native', 'next', 'node', 'output',
    'outputs', 'package', 'self', 'settings', 'sim', 'states', 'structure',
    'type', 'units', 'use', 'vars', 'param', 'in', 'out', 'state', 'der', 'var',
    'log')
$syntaxDirs = @{}
$clashNames = New-Object 'Collections.Generic.SortedSet[string]' ([StringComparer]::Ordinal)
foreach ($d in $emitDirs.Values) {
    foreach ($cpp in (Get-ChildItem $d -File -Filter '*.cpp')) {
        if ($cpp.Name -eq 'main.cpp' -or $cpp.Name -like '*_c.cpp') { continue }
        $t  = [IO.File]::ReadAllText($cpp.FullName)
        $at = $t.IndexOf('struct Sim::Impl {')
        if ($at -lt 0) { continue }
        # Comments, string and character literals, and preprocessor lines hold
        # words the compiler never looks up, so they come off first, in one
        # pass so that a `//` inside a string is not taken for a comment.
        $t = $t.Substring($at) -replace
            '"(\\.|[^"\\\n])*"|''(\\.|[^''\\\n])*''|//[^\n]*|/\*[\s\S]*?\*/|(?m)^[ \t]*#[^\n]*', ' '
        foreach ($w in [regex]::Matches($t, '\b[A-Za-z_]\w*\b')) {
            if ($clashRefused -notcontains $w.Value) { [void]$clashNames.Add($w.Value) }
        }
    }
}

$clashEvery = @"
// GENERATED by tests/run.ps1 -- do not edit, do not commit.
package clash;

finite Mode { OFF, ON }

node Every {
    settings {
        k: double(m) = 1.0;
        j: double(m) = 2.0 * param.k;
        t: string(16) = "hi";
    }
    inputs  { u: double(m); }
    outputs { y: double(m); q: double(m); }
    states {
        continuous s: double(m) = param.k;
        discrete   d: double(m) = 0.0;
        finite     f: Mode = OFF;
    }
    vars { w: double(m); }

    init() { var.w = param.k; }
    derivative(u) { der.s = in.u; }
    output y() { out.y = state.s; }
    output q(u) { out.q = in.u + state.d; }
    next(u) { next.d = in.u; var.w = in.u; }
    final() { }
}
"@
$clashArr = @"
// GENERATED by tests/run.ps1 -- do not edit, do not commit.
package clash;

node Arr {
    outputs { y: double(m); }
    states {
        discrete   d [2]: double(m) = 0.0;
        continuous c [2]: double(m) = 1.0;
    }
    derivative() { der.c[0] = 0.0; der.c[1] = 0.0; }
    output() { out.y = state.d[0]; }
    next() { next.d[1] = 1.0; }
}
"@
Set-Content (Join-Path $clashPkg 'Every.se') $clashEvery -Encoding utf8
Set-Content (Join-Path $clashPkg 'Arr.se')   $clashArr   -Encoding utf8

$clashBody = New-Object Collections.Generic.List[string]
foreach ($n in $clashNames) {
    $clashBody.Add("        node ${n}: Every {};")
    $clashBody.Add("        0.0 --> ${n}.u;")
}
foreach ($c in @(@('ClashStatic', ''), @('ClashDynamic', "        node arr_: Arr {};`n"))) {
    Set-Content (Join-Path $clashPkg ($c[0] + '.se')) -Encoding utf8 @"
// GENERATED by tests/run.ps1 -- do not edit, do not commit.
package clash;

node $($c[0]) {
    structure {
$($c[1])$($clashBody -join "`n")
    }
}
"@
    Set-Content (Join-Path $clashPkg ($c[0] + '.se-sim')) -Encoding utf8 @"
sim $($c[0]) {
    sim.root     = clash.$($c[0]);
    sim.step     = 10 (ms);
    sim.duration = 10 (ms);
}
"@
    $cOut = Join-Path $clashRoot ($c[0].ToLower())
    $cErr = (& $sec --no-color --no-default-roots --quiet --max-errors=0 --emit `
                    -I ($clashRoot -replace '\\', '/') -o ($cOut -replace '\\', '/') `
                    ((Join-Path $clashPkg ($c[0] + '.se-sim')) -replace '\\', '/') 2>&1 | Out-String)
    if ($LASTEXITCODE -eq 0) {
        Write-Host ("ok   $($c[0]) --emit ($($clashNames.Count) instances named after " +
                    "the generated code's identifiers)") -ForegroundColor Green
        $script:pass++
        $syntaxDirs[$c[0]] = $cOut
    } else {
        Write-Host ("FAIL $($c[0]) --emit ($($clashNames.Count) instances)") -ForegroundColor Red
        Write-Host $cErr
        $script:fail++
    }
}


# The cases in the suite that MUST NOT COMPILE.
#
# Section 10.5 put `sim` in scope of every body. That is only safe because
# the surface it widens is NOT the one section 10.2 confines: a leaf holds
# a plain se_rt::RunView, and preamble() shadows it with an
# se_rt::RunControl in init() and next() alone. Section 10.6 rests on the
# same split -- `sim.check_*` observes and is legal everywhere, `sim.require`
# halts and is not. Nothing else here would notice a refactor that injected
# RunControl everywhere or moved a halting member onto RunView, so these
# assert the negative by compiling it and requiring the failure.
#
# Each case pins THREE conditions, because "the compile failed" on its own
# would pass for a typo: it must fail, name the confined member on RunView,
# and say nothing about the member on the next line -- the positive half of
# the same claim, which has to still work.
#
# Kept outside tests/emit deliberately: the compile loop below builds every
# case it finds there and expects success. Defined up here because both the
# MSVC leg and the Linux leg (tests/linux.sh) check them.
$cppFail = @(
    @{ name = 'PureStop'; member = 'stop';    legal = 'time';
       note = 'sim.stop in output() is a compile error at the .se line, and sim.time() is not' },
    @{ name = 'PureReq';  member = 'require'; legal = 'check_near';
       note = 'sim.require in output() is a compile error at the .se line, and sim.check_near() is not' },
    # Section 8.3a: an output group writes through a view of its own
    # outputs, so writing another group's is "no such member" too.
    @{ name = 'GrpWrite'; member = 'tau_out'; legal = 'w_out'; type = 'Out_w_out';
       note = "an output group writing another group's output is a compile error at the .se line" }
)

# -----------------------------------------------------------------------------
#  Compile the generated C++, and run the one model with a closed form.
# -----------------------------------------------------------------------------
#  Emitting code that does not compile is the failure mode that matters most,
#  so the suite goes looking for a compiler rather than quietly skipping.
$cl = Get-Command cl -ErrorAction SilentlyContinue
if (-not $cl) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vcvars = $null
    if (Test-Path $vswhere) {
        $vsRoot = & $vswhere -latest -products * -property installationPath 2>$null
        if ($vsRoot) {
            $candidate = Join-Path $vsRoot 'VC\Auxiliary\Build\vcvars64.bat'
            if (Test-Path $candidate) { $vcvars = $candidate }
        }
    }
    if ($vcvars) {
        # Import the compiler environment into this session, so the compile
        # steps below work from a plain shell.
        & cmd /c "call ""$vcvars"" >nul 2>&1 && set" | ForEach-Object {
            if ($_ -match '^([^=]+)=(.*)$') {
                Set-Item -Path ("env:" + $matches[1]) -Value $matches[2] -ErrorAction SilentlyContinue
            }
        }
        $cl = Get-Command cl -ErrorAction SilentlyContinue
        if ($cl) { Write-Host "note: loaded the MSVC environment from $vcvars" -ForegroundColor DarkGray }
    }
}
if (-not $cl) {
    Write-Host "skip generated-code compile: cl not found (run from a Developer Command Prompt)" -ForegroundColor Yellow
} elseif (-not $Update) {
    # Native tools write to stderr, which 'Stop' would turn into a terminating
    # error before the exit code could be looked at.
    $ErrorActionPreference = 'Continue'
    foreach ($name in ($emitDirs.Keys | Sort-Object)) {
        $dir = $emitDirs[$name]
        Push-Location $dir
        # A child PowerShell, because the script hands cl's output straight to
        # its console: only a separate process lets this capture it and look
        # for warnings.
        $out = (& powershell -NoProfile -File '.\build.ps1' exe 2>&1 | Out-String)
        $code = $LASTEXITCODE
        Pop-Location
        if ($code -eq 0 -and $out -notmatch 'warning') {
            Write-Host "ok   build/emit/$name : generated C++ compiles clean" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL build/emit/$name : generated C++ did not compile clean" -ForegroundColor Red
            Write-Host $out
            $script:fail++
        }
    }

    foreach ($cf in $cppFail) {
        $cfOut = Join-Path $emitOut $cf.name
        if (Test-Path $cfOut) { Remove-Item -Recurse -Force $cfOut }
        New-Item -ItemType Directory -Force $cfOut | Out-Null
        $cfArg = $cfOut.Replace('\', '/')
        & $sec --no-color --no-default-roots --quiet --emit -I 'tests/cppfail/lib' -o $cfArg ("tests/cppfail/" + $cf.name + ".se-sim")
        if ($LASTEXITCODE -ne 0) {
            Write-Host ("FAIL tests/cppfail/" + $cf.name +
                        ".se-sim : should emit cleanly, sec refused it") -ForegroundColor Red
            $script:fail++
            continue
        }
        Push-Location $cfOut
        $cfLog  = (& powershell -NoProfile -File '.\build.ps1' exe 2>&1 | Out-String)
        $cfCode = $LASTEXITCODE
        Pop-Location
        $cfType = 'RunView'
        if ($cf.type) { $cfType = $cf.type }
        $named  = ($cfLog -match ("'" + $cf.member + "'")) -and ($cfLog -match $cfType)
        $quiet  = ($cfLog -notmatch ("'" + $cf.legal + "'"))
        $atLine = ($cfLog -match ($cf.name + '\.se'))
        if ($cfCode -ne 0 -and $named -and $quiet -and $atLine) {
            Write-Host ("ok   tests/cppfail/" + $cf.name + " : " + $cf.note) -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL tests/cppfail/" + $cf.name + " : expected C2039 on '" +
                        $cf.member + "' at the .se line") -ForegroundColor Red
            Write-Host ("     exit=" + $cfCode + " named=" + $named + " quiet=" + $quiet +
                        " at_se_line=" + $atLine)
            Write-Host $cfLog
            $script:fail++
        }
    }

    # The models named after the generated code's identifiers, built above
    # the must-fail cases: build.ps1's flags, syntax only.
    foreach ($name in ($syntaxDirs.Keys | Sort-Object)) {
        Push-Location $syntaxDirs[$name]
        $synOut = (& cl /nologo /std:c++20 /EHsc /W4 /permissive- /utf-8 /D_CRT_SECURE_NO_WARNINGS `
                      /Zs main.cpp "$name.cpp" 2>&1 | Out-String)
        $synCode = $LASTEXITCODE
        Pop-Location
        if ($synCode -eq 0 -and $synOut -notmatch 'warning') {
            Write-Host "ok   build/emit/$name : passes a syntax-only compile clean" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL build/emit/$name : did not pass a syntax-only compile clean" -ForegroundColor Red
            Write-Host $synOut
            $script:fail++
        }
    }

    # SPECIFICATION 6.13 -- node tests, through tools/nodetest.ps1: the same
    # emit/build/run a developer uses by hand, so the suite and the script
    # cannot drift apart. The script finds every stdlib file with a `tests`
    # section itself, so adding tests to a block never means editing this.
    #
    # tests/nodetest holds the runner's own cases: `Every` reaches every
    # column namespace, `EnumCells` writes enumerators in cells (SPEC 7.2a),
    # `Machine` checks a mode and the jump it causes in one next() (SPEC 6.4),
    # `Swap` that `next.` is buffered for every kind of state, `Groups` calls only the output groups
    # a set expects, each through its own view (SPEC 8.3a), and `Fails` MUST
    # fail -- a runner that printed "ok" for everything would pass every other
    # case here. The script
    # is invoked in process: its `exit` returns here with $LASTEXITCODE set.
    $nodetest = Join-Path $root 'tools/nodetest.ps1'
    & $nodetest -I @('stdlib', 'tests/nodetest/lib', 'tests/emit/lib', 'examples') -Out 'build/test' `
        'stdlib' 'tests/nodetest/lib/nt/Every.se' 'tests/nodetest/lib/nt/EnumCells.se' `
        'tests/nodetest/lib/nt/Machine.se' 'tests/nodetest/lib/nt/Groups.se' `
        'tests/nodetest/lib/nt/Swap.se' 'tests/emit/lib/vararr/Line.se' `
        'examples/user_input/SelectSource.se'
    if ($LASTEXITCODE -eq 0) {
        Write-Host ("ok   tools/nodetest.ps1 : every tested stdlib node, nt.Every, " +
                    "nt.EnumCells, nt.Machine, nt.Groups and user_input.SelectSource") -ForegroundColor Green
        $script:pass++
    } else {
        Write-Host ("FAIL tools/nodetest.ps1 : node tests, exit " + $LASTEXITCODE) `
            -ForegroundColor Red
        $script:fail++
    }
    # Write-Host is the information stream (6) in PowerShell 5, so that is what
    # has to be redirected for the output to be looked at.
    $ntFail = (& $nodetest -I @('tests/nodetest/lib') -Out 'build/test' `
                   'tests/nodetest/lib/nt/Fails.se' 6>&1 | Out-String)
    $ntCode = $LASTEXITCODE
    if ($ntCode -eq 1 -and $ntFail.Contains('FAIL nt.Fails : "doubling", 1 of 2 row(s)')) {
        Write-Host "ok   tests/nodetest/lib/nt/Fails.se : a failing row fails its set and the run" `
            -ForegroundColor Green
        $script:pass++
    } else {
        Write-Host ("FAIL tests/nodetest/lib/nt/Fails.se : expected exit 1 and the failing " +
                    "row, got exit " + $ntCode) -ForegroundColor Red
        Write-Host $ntFail
        $script:fail++
    }

    # The web monitor (SPEC 14.3): Decay run in the background with --debug
    # and --monitor and driven over HTTP and a WebSocket, as a browser would.
    # The script prints one ok/FAIL line per check.
    if ($emitDirs.ContainsKey('Decay')) {
        $mt = & powershell -NoProfile -File (Join-Path $root 'tests\emit\monitor_test.ps1') `
                -Dir $emitDirs['Decay'] 2>&1
        $mtLines = 0
        foreach ($line in $mt) {
            $text = "$line"
            if ($text.StartsWith('ok   ')) {
                Write-Host $text -ForegroundColor Green
                $script:pass++
                $mtLines++
            } elseif ($text.StartsWith('FAIL ')) {
                Write-Host $text -ForegroundColor Red
                $script:fail++
                $mtLines++
            }
        }
        if ($mtLines -eq 0) {
            Write-Host "FAIL tests/emit/monitor_test.ps1 : reported nothing" -ForegroundColor Red
            Write-Host ($mt | Out-String)
            $script:fail++
        }
    }

    # The pipe host (SPEC 14.4): five of the models above run by another
    # program, through the Python client in examples/pipe. One line per group of
    # checks. tests/linux.sh runs the same script.
    $python = Get-Command python -ErrorAction SilentlyContinue
    if (-not $python) {
        Write-Host "skip tests/emit/pipe_test.py : no python on PATH" -ForegroundColor DarkGray
    } else {
        $pipeArgs = @('tests/emit/pipe_test.py')
        foreach ($p in @('Decay=Decay', 'InDrive=InDrive', 'Text=Text', 'Noisy=Noisy', 'drivetrain=Drivetrain')) {
            $dir, $exeName = $p.Split('=')
            $pipeArgs += ($exeName + '=' + (Join-Path $emitDirs[$dir] "build\release\bin\$exeName.exe"))
        }
        $pt = & $python.Source $pipeArgs[0] 'tests/emit/pipe_test.py' @($pipeArgs[1..5]) 2>&1
        $ptLines = 0
        foreach ($line in $pt) {
            $text = "$line"
            if ($text.StartsWith('ok   ')) {
                Write-Host $text -ForegroundColor Green
                $script:pass++
                $ptLines++
            } elseif ($text.StartsWith('FAIL ')) {
                Write-Host $text -ForegroundColor Red
                $script:fail++
                $ptLines++
            }
        }
        if ($ptLines -ne 7) {
            Write-Host "FAIL tests/emit/pipe_test.py : reported $ptLines of 7" -ForegroundColor Red
            Write-Host ($pt | Out-String)
            $script:fail++
        }
    }

    # The FMU (SPEC 14.5): five of the models above built as FMUs and run by
    # FMPy, a host that is not ours. It is a download, so the check is skipped
    # where nobody has made this folder:
    #     python -m venv build\fmi-tools\win
    #     build\fmi-tools\win\Scripts\python -m pip install fmpy
    $fmpy = Join-Path $root 'build\fmi-tools\win\Scripts\python.exe'
    if (-not (Test-Path $fmpy)) {
        Write-Host "skip tests/emit/fmu_test.py : no FMPy in build\fmi-tools\win" -ForegroundColor DarkGray
    } else {
        $fmuArgs = @('-B', 'tests/emit/fmu_test.py', 'tests/emit/fmu_test.py')
        foreach ($p in @('Fmu=Fmu', 'drivetrain=Drivetrain', 'InDrive=InDrive', 'Text=Text', 'ArrSt=ArrSt')) {
            $dir, $exeName = $p.Split('=')
            $fmuArgs += ($exeName + '=' + $emitDirs[$dir])
        }
        $ft = & $fmpy @fmuArgs 2>&1
        $ftLines = 0
        foreach ($line in $ft) {
            $text = "$line"
            if ($text.StartsWith('ok   ')) {
                Write-Host $text -ForegroundColor Green
                $script:pass++
                $ftLines++
            } elseif ($text.StartsWith('FAIL ')) {
                Write-Host $text -ForegroundColor Red
                $script:fail++
                $ftLines++
            }
        }
        if ($ftLines -ne 10) {
            Write-Host "FAIL tests/emit/fmu_test.py : reported $ftLines of 10" -ForegroundColor Red
            Write-Host ($ft | Out-String)
            $script:fail++
        }
    }

    # The Python package (python/), against six of the models above. It needs
    # NumPy: the Python on PATH, or the one of the FMU's test.
    $py = $null
    foreach ($p in @($(if ($python) { $python.Source }), $fmpy)) {
        if ($py -or -not $p -or -not (Test-Path $p)) { continue }
        & $p -c "import sys, importlib.util as u; sys.exit(0 if u.find_spec('numpy') and sys.version_info >= (3, 9) else 1)"
        if ($LASTEXITCODE -eq 0) { $py = $p }
    }
    if (-not $py) {
        Write-Host "skip tests/emit/python_test.py : no python with NumPy" -ForegroundColor DarkGray
    } else {
        $pyArgs = @('-B', 'tests/emit/python_test.py', 'tests/emit/python_test.py', $sec)
        foreach ($p in @('Fmu=Fmu', 'drivetrain=Drivetrain', 'InDrive=InDrive', 'Text=Text', 'ArrSt=ArrSt', 'IcLink=IcLink', 'Inc=Inc')) {
            $dir, $exeName = $p.Split('=')
            $pyArgs += ($exeName + '=' + $emitDirs[$dir])
        }
        $yt = & $py @pyArgs 2>&1
        $ytLines = 0
        foreach ($line in $yt) {
            $text = "$line"
            if ($text.StartsWith('ok   ')) {
                Write-Host $text -ForegroundColor Green
                $script:pass++
                $ytLines++
            } elseif ($text.StartsWith('FAIL ')) {
                Write-Host $text -ForegroundColor Red
                $script:fail++
                $ytLines++
            }
        }
        if ($ytLines -ne 10) {
            Write-Host "FAIL tests/emit/python_test.py : reported $ytLines of 10" -ForegroundColor Red
            Write-Host ($yt | Out-String)
            $script:fail++
        }
    }

    # `build.ps1 lib` has to produce a library a stranger can use: the headers
    # (the model's and the C interface's, SPEC 14.2, and the web monitor and pipe
    # host main.cpp includes, SPEC 14.3 and 14.4) and the .lib, and nothing else. The consumer is the emitted main.cpp,
    # copied OUT of the emit directory and compiled with only include\ on its
    # path, so a header that leaned on anything but itself would fail here.
    if ($emitDirs.ContainsKey('Decay')) {
        $libDir = $emitDirs['Decay']
        Push-Location $libDir
        $out = (& powershell -NoProfile -File '.\build.ps1' lib 2>&1 | Out-String)
        $code = $LASTEXITCODE
        Pop-Location
        $inc = Join-Path $libDir 'build\release\include'
        $lib = Join-Path $libDir 'build\release\lib\Decay.lib'
        $made = (Test-Path (Join-Path $inc 'Decay.hpp')) -and (Test-Path $lib) -and
                (Test-Path (Join-Path $inc 'se_sim.h')) -and
                (Test-Path (Join-Path $inc 'se_serve.hpp')) -and
                (Test-Path (Join-Path $inc 'se_pipe.hpp')) -and
                ((Get-ChildItem -File $inc | Measure-Object).Count -eq 4)
        $consumer = Join-Path $root 'build\emit\lib-consumer'
        if (Test-Path $consumer) { Remove-Item -Recurse -Force $consumer }
        New-Item -ItemType Directory -Force $consumer | Out-Null
        Copy-Item (Join-Path $libDir 'main.cpp') $consumer
        Push-Location $consumer
        $cout = (& cl /nologo /std:c++20 /EHsc /W4 /permissive- /utf-8 /MD "/I$inc" `
                     main.cpp /Fe:consumer.exe /link $lib 2>&1 | Out-String)
        $linked = ($LASTEXITCODE -eq 0 -and $cout -notmatch 'warning')
        $ran = $false
        if ($linked) {
            & '.\consumer.exe' 2>&1 | Out-Null
            $ran = ($LASTEXITCODE -eq 0)
        }
        Pop-Location
        if ($code -eq 0 -and $made -and $out -notmatch 'warning' -and $linked -and $ran) {
            Write-Host ("ok   build/emit/Decay : build.ps1 lib gives a header and a .lib " +
                        "that a program links with nothing else") -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/Decay : build.ps1 lib (built=$made linked=$linked " +
                        "ran=$ran)") -ForegroundColor Red
            Write-Host $out
            Write-Host $cout
            $script:fail++
        }
    }

    # `build.ps1 test` builds in debug with AddressSanitizer unasked, runs the
    # exe and passes on exit 0. A machine without the optional ASan component
    # still tests, unsanitized, and the script has to say so rather than fail.
    if ($emitDirs.ContainsKey('Decay')) {
        Push-Location $emitDirs['Decay']
        $out = (& powershell -NoProfile -File '.\build.ps1' test 2>&1 | Out-String)
        $code = $LASTEXITCODE
        Pop-Location
        $sanitized = $out -match 'test: passed \(AddressSanitizer\)'
        $fallback = ($out -match 'AddressSanitizer is not installed') -and
                    ($out -match 'test: passed')
        if ($code -eq 0 -and ($sanitized -or $fallback) -and $out -notmatch 'warning') {
            $how = if ($sanitized) { 'under AddressSanitizer' } else { 'without ASan (not installed)' }
            Write-Host "ok   build/emit/Decay : build.ps1 test passes, $how" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL build/emit/Decay : build.ps1 test" -ForegroundColor Red
            Write-Host $out
            $script:fail++
        }
    }

    # Decay is x(t) = exp(-k t) with k = 2, so the recorded column is checkable
    # against the closed form rather than against a golden file.
    if ($emitDirs.ContainsKey('Decay')) {
        $decayDir = $emitDirs['Decay']
        Push-Location $decayDir
        & '.\build\release\bin\Decay.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $worst = 0.0
        $csv = Join-Path $decayDir 'decay.csv'
        if ($ran -and (Test-Path $csv)) {
            $rows = Get-Content $csv | Select-Object -Skip 1
            foreach ($line in $rows) {
                if (-not $line) { continue }
                $c = $line -split ','
                $t = [double]$c[0]
                $x = [double]$c[1]
                $err = [Math]::Abs($x - [Math]::Exp(-2.0 * $t))
                if ($err -gt $worst) { $worst = $err }
            }
        } else {
            $worst = [double]::PositiveInfinity
        }
        if ($worst -lt 1e-9) {
            Write-Host ("ok   build/emit/Decay : rk4 matches exp(-2t), max error " +
                        $worst.ToString('E2')) -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/Decay : max error " + $worst) -ForegroundColor Red
            $script:fail++
        }
    }

    # SPECIFICATION 5.2 -- a record wire converts field by field, the same way a
    # scalar port does. RecConv drives 1000/2000/3000 mm through a Vec3(m) port
    # and sums the three, so the recorded column is 6 exactly. Drop the
    # conversion and it reads 6000, so this is a real check and not a smoke test.
    if ($emitDirs.ContainsKey('RecConv')) {
        $rcDir = $emitDirs['RecConv']
        Push-Location $rcDir
        & '.\build\release\bin\RecConv.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $worst = [double]::PositiveInfinity
        $csv = Join-Path $rcDir 'recconv.csv'
        if ($ran -and (Test-Path $csv)) {
            $worst = 0.0
            foreach ($line in (Get-Content $csv | Select-Object -Skip 1)) {
                if (-not $line) { continue }
                $err = [Math]::Abs([double]($line -split ',')[1] - 6.0)
                if ($err -gt $worst) { $worst = $err }
            }
        }
        if ($worst -lt 1e-12) {
            Write-Host ("ok   build/emit/RecConv : Vec3(mm) into Vec3(m) converts " +
                        "per field") -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/RecConv : expected 6 m, off by " + $worst) `
                -ForegroundColor Red
            $script:fail++
        }
    }

    # SPECIFICATION 13.5 -- a port is addressable at any level of nesting. Seven
    # columns, one per way a producer chain can end: the root's own output, a
    # composite output, a composite input, two fields of a record leaf input,
    # and leaf inputs ending on a setting and on a literal. Every expected value
    # is distinct, and every wire in the model converts, so dropping the chain
    # walk, the conversion or the flattened field index moves a column by a
    # factor of a thousand or onto a different field of the Vec3.
    if ($emitDirs.ContainsKey('PortPath')) {
        $ppDir = $emitDirs['PortPath']
        Push-Location $ppDir
        & '.\build\release\bin\PortPath.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $want = @(8.0, 7.5, 0.5, 1.0, 3.0, 4.0, 0.5)
        $worst = [double]::PositiveInfinity
        $csv = Join-Path $ppDir 'portpath.csv'
        if ($ran -and (Test-Path $csv)) {
            $worst = 0.0
            foreach ($line in (Get-Content $csv | Select-Object -Skip 1)) {
                if (-not $line) { continue }
                $cols = $line -split ','
                for ($c = 0; $c -lt $want.Count; $c++) {
                    $err = [Math]::Abs([double]$cols[$c + 1] - $want[$c])
                    if ($err -gt $worst) { $worst = $err }
                }
            }
        }
        if ($worst -lt 1e-12) {
            Write-Host ("ok   build/emit/PortPath : ports read through their " +
                        "producers at every level") -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/PortPath : a column is off by " + $worst) `
                -ForegroundColor Red
            $script:fail++
        }
    }

    # `se.kin.QuatExp` and `se.kin.QuatLog` against their closed forms and
    # against each other. See tests/emit/lib/qexp/QExp.se for what every column
    # is for; the short version is that qId and qTiny straddle the 1e-8 Taylor
    # crossover on BOTH maps, qGen's three distinct components catch a
    # transposed axis through the round trip, and qWrap is the one case the
    # round trip cannot check itself -- a rotation past pi, which has to come
    # back the short way round or a washout leak unwinds the wrong direction.
    # RELATIVE tolerance, because qTiny.x is 5e-10 and an absolute bound would
    # pass it whatever it held.
    if ($emitDirs.ContainsKey('QExp')) {
        $qeDir = $emitDirs['QExp']
        Push-Location $qeDir
        & '.\build\release\bin\QExp.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        # Written out rather than computed, so an expected column is a fact
        # about exp() and log() and not a second evaluation of the same library
        # call the model already made. sqrt(1/2); cos 1; sin(1)/3; 2 sin(1)/3;
        # cos 2; 4 - 2 pi.
        $want = @(
            # exp(v): qId, q90, qGen, qTiny
            1.0, 0.0,
            0.70710678118654752, 0.70710678118654752,
            0.54030230586813977,
            0.28049032826929884, 0.56098065653859767, 0.56098065653859767,
            1.0, 5.0e-10,
            # log(exp(v)) == v, the same four
            0.0,
            1.5707963267948966,
            0.66666666666666667, 1.3333333333333333, 1.3333333333333333,
            1.0e-9,
            # 4 rad about z: w goes negative, and log brings it back the short
            # way as 4 - 2 pi. Without the qw >= 0 flip this column reads +4.
            -0.41614683654714239, -2.2831853071795865)
        $worst = [double]::PositiveInfinity
        $csv = Join-Path $qeDir 'qexp.csv'
        if ($ran -and (Test-Path $csv)) {
            $worst = 0.0
            foreach ($line in (Get-Content $csv | Select-Object -Skip 1)) {
                if (-not $line) { continue }
                $cols = $line -split ','
                for ($c = 0; $c -lt $want.Count; $c++) {
                    $scale = [Math]::Max(1.0, [Math]::Abs($want[$c]))
                    $err = [Math]::Abs([double]$cols[$c + 1] - $want[$c]) / $scale
                    if ($err -gt $worst) { $worst = $err }
                }
            }
        }
        # The CSV carries %.9g, so 1e-9 is the floor a correct column can reach.
        if ($worst -lt 1e-8) {
            Write-Host ("ok   build/emit/QExp : QuatExp/QuatLog match their closed " +
                        "forms on both sides of the Taylor crossover, round-trip, " +
                        "and take the short way past pi, max error " +
                        $worst.ToString('E2')) -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/QExp : a column is off by " + $worst) `
                -ForegroundColor Red
            $script:fail++
        }
    }

    # SPECIFICATION 6.4 / 9.6 -- a jump of a continuous state. Three columns,
    # each pinning a different claim, and each moved hard by deleting the next()
    # that produces it. See tests/emit/lib/adj/Adjust.se for the full argument.
    #
    #   rot.r    RK4 is not symplectic, so a point on the unit circle spirals
    #            off it: with no next() this column decays to 0.9219 over the
    #            two seconds. With one, the state is renormalised every step and
    #            the column holds at |R(i*theta)| = 0.99959, theta = w*h -- one
    #            step's worth off the manifold, because out.r is published from
    #            the state the SOLVER left. That plateau is therefore also the
    #            check that a jump does NOT stand in for normalising in
    #            output(), which SPECIFICATION 6.4 says in as many words.
    #
    #   clamp.y  A ramp against a limit that arrives on a wire, so In_next is
    #            non-empty and the parameter list is doing its 8.3 job. It
    #            plateaus at lim + h, not at lim, and that is what pins the
    #            PLACEMENT: the commit is below the recorder, so every row
    #            reports the state before the jump and the advance has already
    #            added one step to the clamped value. Move it above record_row()
    #            and this column reads 1.00 instead of 1.01.
    #
    #   free.y   exp(-2t), from a node with no next() at all, sharing the
    #            model with two that have one. Byte-identical with the feature
    #            and without it, which is what says an untouched node stays
    #            untouched -- no Adj member, no binding, no call.
    if ($emitDirs.ContainsKey('Adjust')) {
        $adDir = $emitDirs['Adjust']
        Push-Location $adDir
        & '.\build\release\bin\Adjust.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        # |1 + z + z^2/2 + z^3/6 + z^4/24| at z = i*0.6283185307179586, written
        # out rather than recomputed: the plateau is a fact about RK4's
        # stability polynomial and not a second evaluation of the model.
        $rho = 0.99959371900632380
        $worst = [double]::PositiveInfinity
        $csv = Join-Path $adDir 'adjust.csv'
        if ($ran -and (Test-Path $csv)) {
            $worst = 0.0
            foreach ($line in (Get-Content $csv | Select-Object -Skip 1)) {
                if (-not $line) { continue }
                $c = $line -split ','
                $t = [double]$c[0]
                $wantR = $rho
                if ($t -eq 0.0) { $wantR = 1.0 }
                $wantC = 1.01
                if ($t -le 1.0) { $wantC = $t }
                $errs = @([Math]::Abs([double]$c[1] - $wantR),
                          [Math]::Abs([double]$c[2] - $wantC),
                          [Math]::Abs([double]$c[3] - [Math]::Exp(-2.0 * $t)))
                foreach ($e in $errs) { if ($e -gt $worst) { $worst = $e } }
            }
        }
        if ($worst -lt 1e-8) {
            Write-Host ("ok   build/emit/Adjust : next() holds the state on the " +
                        "manifold, clamps below the recorder, and leaves an " +
                        "unadjusted node alone, max error " +
                        $worst.ToString('E2')) -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/Adjust : a column is off by " + $worst) `
                -ForegroundColor Red
            $script:fail++
        }
    }

    # SPECIFICATION 6.4b -- se.kin.QuatIntegrator's jump map, in the closed
    # attitude loop it exists for: a constant body rate through
    # AngRateToQuatRate into the integrator and back to its own q input. The
    # loop is schedulable only because the integrator's output() has an empty
    # parameter list, so this is also the SPECIFICATION 8.5 sort root doing its
    # job on a cycle that is otherwise all feedthrough.
    #
    # Two instances, because the two claims need opposite step sizes.
    #
    #   qiS   |w| = 3 rad/s about (1,2,2)/3, turning 0.015 rad per step, so RK4
    #         is good to a nanoradian over the run and all four components can
    #         be held against q(t) = (cos 1.5t, sin(1.5t)*(1,2,2)/3). Three
    #         distinct vector components, so a transposed or mis-signed axis in
    #         the Hamilton product moves a column. Says nothing about next():
    #         its norm drift is around 1e-13.
    #
    #   nF.n  |w| = 120 rad/s about z, turning 0.6 rad per step, where RK4
    #         amplifies by |R(0.6i)| = 0.99969 each step. With next() the norm
    #         is pinned every step and this column holds at that single-step
    #         value; without it, 200 steps compound to 0.93997. Sixty times the
    #         residual, and verified by negative control before it was recorded.
    if ($emitDirs.ContainsKey('QInt')) {
        $qiDir = $emitDirs['QInt']
        Push-Location $qiDir
        & '.\build\release\bin\QInt.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        # |1 + z + z^2/2 + z^3/6 + z^4/24| at z = 0.6i, written out rather than
        # recomputed: the plateau is a fact about RK4's stability polynomial.
        $rho = 0.999690532114814
        $worst = [double]::PositiveInfinity
        $csv = Join-Path $qiDir 'qint.csv'
        if ($ran -and (Test-Path $csv)) {
            $worst = 0.0
            foreach ($line in (Get-Content $csv | Select-Object -Skip 1)) {
                if (-not $line) { continue }
                $c = $line -split ','
                $t = [double]$c[0]
                $a = 1.5 * $t
                $sn = [Math]::Sin($a)
                $wantN = $rho
                if ($t -eq 0.0) { $wantN = 1.0 }
                # Each element parenthesised: in PowerShell the comma binds
                # TIGHTER than the arithmetic operators, so `@(x, $sn / 3.0)`
                # divides the ARRAY and throws op_Division on Object[] -- and
                # then $want silently keeps whatever the previous block left in
                # it, which is a passing-looking failure in some other column.
                # next() holds qw >= 0, and cos(1.5t) crosses zero at
                # t = pi/3, so past there the state is -q(t): same rotation.
                $sg = 1.0
                if ([Math]::Cos($a) -lt 0.0) { $sg = -1.0 }
                $want = @(($sg * [Math]::Cos($a)), ($sg * $sn / 3.0),
                          ($sg * 2.0 * $sn / 3.0), ($sg * 2.0 * $sn / 3.0), $wantN)
                for ($i = 0; $i -lt $want.Count; $i++) {
                    $err = [Math]::Abs([double]$c[$i + 1] - $want[$i])
                    if ($err -gt $worst) { $worst = $err }
                }
            }
        }
        if ($worst -lt 1e-8) {
            Write-Host ("ok   build/emit/QInt : the attitude loop closes, matches " +
                        "its closed form, and next() holds |q| against RK4, " +
                        "max error " + $worst.ToString('E2')) -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/QInt : a column is off by " + $worst) `
                -ForegroundColor Red
            $script:fail++
        }
    }

    # SPECIFICATION 6.4b -- se.kin.QuatLeakyIntegrator, the rotation channel's
    # B14, against a closed form that is not a restatement of the block.
    #
    # A CONSTANT body rate about a fixed axis collapses the SO(3) problem to a
    # scalar one exactly: log q starts at zero, so it starts parallel to w, and
    # the bracket w - wc*log q keeps it parallel forever. The angle then obeys
    # theta_dot = |w| - wc*theta, so theta(t) = (|w|/wc)(1 - e^-wc*t) and
    # q = (cos(theta/2), sin(theta/2)*axis) -- which checks the log map, the
    # leak, the Hamilton product and the integration in one column set.
    #
    # |w| = 0.3 rad/s and wc = 0.2 rad/s, so theta rises to 1.5 rad and reaches
    # 1.297 by t = 10 s. Well under pi throughout, so the shortest-rotation flip
    # never engages; two time constants, so the exponential and not the initial
    # slope is carrying the answer. Drop the leak term and the column reads
    # theta = 3 rad instead of 1.297.
    #
    # The axis is (1,2,2)/3, so all four components move and are mutually
    # distinct: a transposed axis, or a leak applied to the wrong component,
    # moves a column rather than cancelling.
    if ($emitDirs.ContainsKey('QLeak')) {
        $qlDir = $emitDirs['QLeak']
        Push-Location $qlDir
        & '.\build\release\bin\QLeak.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $worst = [double]::PositiveInfinity
        $csv = Join-Path $qlDir 'qleak.csv'
        if ($ran -and (Test-Path $csv)) {
            $worst = 0.0
            foreach ($line in (Get-Content $csv | Select-Object -Skip 1)) {
                if (-not $line) { continue }
                $c  = $line -split ','
                $t  = [double]$c[0]
                $th = (0.3 / 0.2) * (1.0 - [Math]::Exp(-0.2 * $t))
                $sh = [Math]::Sin($th / 2.0)
                # Parenthesised for the reason the QInt block spells out: in
                # PowerShell the comma binds tighter than the arithmetic.
                $want = @([Math]::Cos($th / 2.0), ($sh / 3.0),
                          (2.0 * $sh / 3.0), (2.0 * $sh / 3.0))
                for ($i = 0; $i -lt $want.Count; $i++) {
                    $err = [Math]::Abs([double]$c[$i + 1] - $want[$i])
                    if ($err -gt $worst) { $worst = $err }
                }
            }
        }
        if ($worst -lt 1e-8) {
            Write-Host ("ok   build/emit/QLeak : the washout leak matches " +
                        "(|w|/wc)(1 - e^-wc*t) on all four components, " +
                        "max error " + $worst.ToString('E2')) -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/QLeak : a column is off by " + $worst) `
                -ForegroundColor Red
            $script:fail++
        }
    }

    # SPECIFICATION 6.9.2 -- a setting as a wire source. ParWire drives all
    # three spellings (a whole record, a scalar fanned out to two destinations,
    # and a leaf of a record) from `(mm/s^2)` settings into `(m/s^2)` ports, so
    # the recorded column is 17 exactly. Both conversion paths are in the sum:
    # lose the per-field walk or the scalar fold and the answer moves by a
    # factor of a thousand, not by a rounding error.
    if ($emitDirs.ContainsKey('ParWire')) {
        $pwDir = $emitDirs['ParWire']
        Push-Location $pwDir
        & '.\build\release\bin\ParWire.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $worst = [double]::PositiveInfinity
        $csv = Join-Path $pwDir 'parwire.csv'
        if ($ran -and (Test-Path $csv)) {
            $worst = 0.0
            foreach ($line in (Get-Content $csv | Select-Object -Skip 1)) {
                if (-not $line) { continue }
                $err = [Math]::Abs([double]($line -split ',')[1] - 17.0)
                if ($err -gt $worst) { $worst = $err }
            }
        }
        if ($worst -lt 1e-12) {
            Write-Host ("ok   build/emit/ParWire : settings on wires convert and " +
                        "fan out") -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/ParWire : expected 17 m/s^2, off by " + $worst) `
                -ForegroundColor Red
            $script:fail++
        }
    }

    # SPECIFICATION 7.2 -- `int` settings read by an emitted expression are
    # widened to double. IntSet divides two `int`s and takes a `max` of an
    # `int`, on both the node's own derived settings and a child binding, so
    # the recorded column is 10 exactly. Integer division gives 9; a bare
    # `int` in `std::max` does not compile, which the build loop reports.
    if ($emitDirs.ContainsKey('IntSet')) {
        $isDir = $emitDirs['IntSet']
        Push-Location $isDir
        & '.\build\release\bin\IntSet.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $worst = [double]::PositiveInfinity
        $csv = Join-Path $isDir 'intset.csv'
        if ($ran -and (Test-Path $csv)) {
            $worst = 0.0
            foreach ($line in (Get-Content $csv | Select-Object -Skip 1)) {
                if (-not $line) { continue }
                $err = [Math]::Abs([double]($line -split ',')[1] - 10.0)
                if ($err -gt $worst) { $worst = $err }
            }
        }
        if ($worst -eq 0.0) {
            Write-Host ("ok   build/emit/IntSet : int settings evaluate in double " +
                        "at configuration") -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/IntSet : expected 10, off by " + $worst) `
                -ForegroundColor Red
            $script:fail++
        }
    }

    # SPECIFICATION 4.5 -- angle absorbed into a positive power of length.
    # AngAbs wires w x r, the tangential and the centripetal terms from
    # math.Cross3 into (m/s) and (m/s^2) ports, which only elaborates under the
    # rule, and computes the same acceleration with kin.TranslateAcc. Columns:
    # w x r, the wired acceleration, the leaf's, and a rad*m flow-down into (m).
    # Every value is exact in binary, so the two accelerations agree to the bit.
    if ($emitDirs.ContainsKey('AngAbs')) {
        $aaDir = $emitDirs['AngAbs']
        Push-Location $aaDir
        & '.\build\release\bin\AngAbs.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $want  = @(0.0, 6.0, 0.0,  -11.0, 10.0, 1.0,  -11.0, 10.0, 1.0,  3.0)
        $worst = [double]::PositiveInfinity
        $csv   = Join-Path $aaDir 'angabs.csv'
        if ($ran -and (Test-Path $csv)) {
            $worst = 0.0
            foreach ($line in (Get-Content $csv | Select-Object -Skip 1)) {
                if (-not $line) { continue }
                $cols = $line -split ','
                for ($k = 0; $k -lt $want.Count; $k++) {
                    $err = [Math]::Abs([double]$cols[$k + 1] - $want[$k])
                    if ($err -gt $worst) { $worst = $err }
                }
            }
        }
        if ($worst -eq 0.0) {
            Write-Host ("ok   build/emit/AngAbs : angle cancels against length on wires " +
                        "and at flow-down, and the wired lever arm matches TranslateAcc") `
                -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/AngAbs : a column is off by " + $worst) `
                -ForegroundColor Red
            $script:fail++
        }
    }

    # Appendix A -- `g` is standard gravity, on a literal, at a setting, on a
    # wire and in a settings file read by the program, whose unit table is a
    # copy of sec's. Columns: 0.5 (g) in m/s^2, a (g) wire into (m/s^2),
    # 250 (mg), 2500 (gram) in kg, 50 (mph) in m/s and 10 (m/s) as (kph) in km/h.
    if ($emitDirs.ContainsKey('Gravity')) {
        $gvDir = $emitDirs['Gravity']
        Push-Location $gvDir
        [IO.File]::WriteAllText((Join-Path $gvDir 'more.se-sim'), "sim More { a = 2 (g);`nm = 500 (gram);`nv = 60 (mph); }`n")
        $worst = 0.0
        foreach ($run in @(
                @{ more = @();                              want = @(4.903325, 2.4516625, 2.4516625, 2.5, 22.352, 36.0) },
                @{ more = @('--settings', 'more.se-sim'); want = @(19.6133, 2.4516625, 2.4516625, 0.5, 26.8224, 36.0) })) {
            if (Test-Path 'gravity.csv') { Remove-Item 'gravity.csv' }
            $more = $run.more
            & '.\build\release\bin\Gravity.exe' @more 2>&1 | Out-Null
            if ($LASTEXITCODE -ne 0 -or -not (Test-Path 'gravity.csv')) { $worst = [double]::PositiveInfinity; break }
            $cols = @(Get-Content 'gravity.csv')[1] -split ','
            for ($k = 0; $k -lt $run.want.Count; $k++) {
                $err = [Math]::Abs([double]$cols[$k + 1] - $run.want[$k])
                if ($err -gt $worst) { $worst = $err }
            }
        }
        Pop-Location
        if ($worst -lt 1e-12) {
            Write-Host ("ok   build/emit/Gravity : g is standard gravity on a literal, a wire " +
                        "and in a settings file, and mph and kph are speeds") -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/Gravity : a column is off by " + $worst) -ForegroundColor Red
            $script:fail++
        }
    }

    # SPECIFICATION 4.5 -- Hz is a cycle a second, on a literal, in a formula, on
    # a wire each way and in a settings file read by the program. Columns: 10 (Hz)
    # in rad/s, f = 10 Hz, 1.5 (kHz), 600 (rpm) in Hz, 2 f in rad/s, the sine of a
    # quarter of a cycle, 0.5 (cycle/s), f times 0.5 m, and f through two wires.
    if ($emitDirs.ContainsKey('Cycles')) {
        $cyDir = $emitDirs['Cycles']
        Push-Location $cyDir
        [IO.File]::WriteAllText((Join-Path $cyDir 'more.se-sim'), "sim More { wn = 1 (Hz);`nf = 120 (rpm);`nn = 1 (rad/s); }`n")
        $worst = 0.0
        $tau = 2 * [Math]::PI
        foreach ($run in @(
                @{ more = @();                              want = @((10 * $tau), 10, 1500, 10, (20 * $tau), 1, ($tau / 2), (5 * $tau), (10 * $tau), 10) },
                @{ more = @('--settings', 'more.se-sim'); want = @($tau, 2, 1500, (1 / $tau), (4 * $tau), [Math]::Sin(0.05 * $tau), ($tau / 2), $tau, (2 * $tau), 2) })) {
            if (Test-Path 'cycles.csv') { Remove-Item 'cycles.csv' }
            $more = $run.more
            & '.\build\release\bin\Cycles.exe' @more 2>&1 | Out-Null
            if ($LASTEXITCODE -ne 0 -or -not (Test-Path 'cycles.csv')) { $worst = [double]::PositiveInfinity; break }
            $cols = @(Get-Content 'cycles.csv')[1] -split ','
            for ($k = 0; $k -lt $run.want.Count; $k++) {
                $err = [Math]::Abs([double]$cols[$k + 1] / $run.want[$k] - 1)   # the file has nine digits
                if ($err -gt $worst) { $worst = $err }
            }
        }
        Pop-Location
        if ($worst -lt 1e-8) {
            Write-Host ("ok   build/emit/Cycles : Hz, rad/s and rpm convert on a literal, in a formula, " +
                        "on a wire and in a settings file") -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/Cycles : a column is off by a factor of 1 + " + $worst) -ForegroundColor Red
            $script:fail++
        }
    }

    # SPECIFICATION 8.6 and 13.4 -- Delay closes a feedback loop through
    # dt.UnitDelay and starts it from an initial value given in mm, on a state
    # declared in a unit parameter. Columns: x, and Scale and Product's energy.
    if ($emitDirs.ContainsKey('Delay')) {
        $dlDir = $emitDirs['Delay']
        Push-Location $dlDir
        & '.\build\release\bin\Delay.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $want = @(@(4.0, 32.0), @(8.0, 128.0), @(10.0, 200.0), @(11.0, 242.0))
        $csv  = Join-Path $dlDir 'delay.csv'
        $bad  = 'the run failed'
        if ($ran -and (Test-Path $csv)) {
            $rows = @(Get-Content $csv | Select-Object -Skip 1 | Where-Object { $_ })
            $bad  = ''
            if ($rows.Count -ne $want.Count) { $bad = "$($rows.Count) rows, not $($want.Count)" }
            for ($i = 0; $i -lt $want.Count -and -not $bad; $i++) {
                $cols = $rows[$i] -split ','
                for ($k = 0; $k -lt 2; $k++) {
                    if ([double]$cols[$k + 1] -ne $want[$i][$k]) {
                        $bad = "row $i is $($rows[$i]), not $($want[$i] -join ', ')"
                    }
                }
            }
        }
        if (-not $bad) {
            Write-Host ("ok   build/emit/Delay : a unit delay closes the loop, from an " +
                        "initial value converted into the state's bound unit") `
                -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/Delay : " + $bad) -ForegroundColor Red
            $script:fail++
        }
    }

    # Divide is plain IEEE division, and Min and Max hand a NaN on from either
    # input. A section 6.13 cell cannot hold an infinity or a NaN, so this is a
    # model, run once per quotient. Columns: num/den, its Abs, then Min and Max
    # against 1 m/s, each wired both ways round. The header pins the label of a
    # port declared `(P/Q)`, whose divisor is a unit parameter.
    if ($emitDirs.ContainsKey('DivZero')) {
        Push-Location $emitDirs['DivZero']
        $head = 'time (s),div.y [m/s],size.y [m/s],min_a.y [m/s],min_b.y [m/s],max_a.y [m/s],max_b.y [m/s]'
        $bad  = ''
        foreach ($c in @(@('6', '2', '0,3,3,1,1,3,3'),
                         @('6', '0', '0,inf,inf,1,1,inf,inf'),
                         @('-6', '0', '0,-inf,inf,-inf,-inf,1,1'),
                         @('0', '0', '0,nan,nan,nan,nan,nan,nan'))) {
            if (Test-Path 'divzero.csv') { Remove-Item 'divzero.csv' }
            & '.\build\release\bin\DivZero.exe' --set "num = $($c[0]) (m)" --set "den = $($c[1]) (s)" 2>&1 | Out-Null
            $code = $LASTEXITCODE
            $csv  = if (Test-Path 'divzero.csv') { @(Get-Content 'divzero.csv') } else { @('', '') }
            # MSVC prints 0/0 as -nan(ind); which NaN it is does not matter.
            $row  = $csv[1] -replace '-?nan(\(ind\))?', 'nan'
            if (-not $bad -and ($code -ne 0 -or $row -ne $c[2])) {
                $bad = "$($c[0])/$($c[1]) exits $code with [$row], not [$($c[2])]"
            }
            if (-not $bad -and $csv[0] -ne $head) { $bad = "the header is [$($csv[0])]" }
        }
        Pop-Location
        if (-not $bad) {
            Write-Host ("ok   build/emit/DivZero : a zero divisor gives inf or nan, and Min and " +
                        "Max pass a nan on from either input") -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/DivZero : " + $bad) -ForegroundColor Red
            $script:fail++
        }
    }

    # SPECIFICATION 6.5 -- array vars in a model with no array state, which has no
    # configure() to size them in. The last row of a 6-tick run: a line of n
    # holds the tick indices, so its oldest is 5 - (n - 1), or -1 if unfilled.
    # A size that is refused is refused by name, before any node's init().
    if ($emitDirs.ContainsKey('VarArr')) {
        Push-Location $emitDirs['VarArr']
        $bad = ''
        foreach ($c in @(@('3', 0, '0.006,3,3,10,5,1,10', ''),
                         @('6', 0, '0.006,6,0,10,8,-1,10', ''),
                         @('0', 0, '0.006,0,0,10,2,4,10', ''),
                         @('-1', 2, '', 'a.line'))) {
            if (Test-Path 'vararr.csv') { Remove-Item 'vararr.csv' }
            # A refusal is expected on stderr, which 5.1 would turn into an error.
            $eap = $ErrorActionPreference
            $ErrorActionPreference = 'Continue'
            $said = (& '.\build\release\bin\VarArr.exe' --set "n = $($c[0])" 2>&1 | Out-String)
            $code = $LASTEXITCODE
            $ErrorActionPreference = $eap
            $row = if (Test-Path 'vararr.csv') { @(Get-Content 'vararr.csv')[-1] } else { '' }
            if (-not $bad -and ($code -ne $c[1] -or $row -ne $c[2] -or -not $said.Contains($c[3]))) {
                $bad = "n = $($c[0]) exits $code with [$row], not [$($c[2])]; said: $said"
            }
        }
        Pop-Location
        if (-not $bad) {
            Write-Host ("ok   build/emit/VarArr : array vars are sized without an array state, " +
                        "and again when their setting moves") -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/VarArr : " + $bad) -ForegroundColor Red
            $script:fail++
        }
    }

    # SPECIFICATION 13.4 -- an initial value whose default reads a setting
    # follows it in the compiled binary, is cut only by `detach`, and is dumped
    # as a linked setting is. One run per case; the first CSV row is the states
    # as they started, the finite one as its number. IcArr is the same through
    # the dynamic lowering, 15.5a.
    function Check-Initial([string]$stem, [string]$what, [string[]]$flags, $want) {
        Push-Location $emitDirs[$stem]
        $csv = $stem.ToLower() + '.csv'
        if (Test-Path $csv) { Remove-Item $csv }
        # A refusal is expected on stderr, which 5.1 would turn into an error.
        $eap = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        $said = (& (".\build\release\bin\$stem.exe") @flags 2>&1 | Out-String)
        $code = $LASTEXITCODE
        $ErrorActionPreference = $eap
        $row  = if (Test-Path $csv) { @(Get-Content $csv)[1] } else { '' }
        Pop-Location
        $flat = $said -replace '\s+', ' '
        $ok = if ($want -is [string]) { $code -eq 0 -and $row -eq $want }
              else { -not (@($want.says) | Where-Object { -not $flat.Contains($_) }) -and
                     ($code -eq $want.code) }
        if ($ok) {
            Write-Host "ok   build/emit/$stem : $what" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL build/emit/$stem : $what" -ForegroundColor Red
            Write-Host "     exit $code, row [$row], said: $flat"
            $script:fail++
        }
    }
    if ($emitDirs.ContainsKey('IcLink')) {
        Check-Initial 'IcLink' 'initial values take the settings they read' @() '0,6,3,2,1,9,3'
        Check-Initial 'IcLink' 'a setting moved at run time moves them, and not the one cut at generation' `
            @('--set', 'start = 5 (m)', '--set', 'left.count = 7', '--set', 'left.phase = FIRED') `
            '0,10,5,7,2,9,5'
        Check-Initial 'IcLink' 'one cut at run time stays put when the setting then moves' `
            @('--set', 'detach left.z = 1 (m)', '--set', 'start = 5 (m)') '0,1,5,2,1,9,5'
        Check-Initial 'IcLink' 'a linked one without detach is refused' @('--set', 'left.z = 1 (m)') `
            @{ code = 2; says = @('left.z: follows left.start', '`detach left.z = ...;`') }
        Check-Initial 'IcLink' 'and one cut at generation is still linked' @('--set', 'right.z = 1 (m)') `
            @{ code = 2; says = @('right.z: follows right.start') }
        Check-Initial 'IcLink' 'the dump says what follows and what was cut' @('--dump-settings') `
            @{ code = 0; says = @('// left.z = 6 (m); follows left.start', 'detach right.z = 9 (m);') }
    }
    if ($emitDirs.ContainsKey('IcArr')) {
        Check-Initial 'IcArr' 'a linked default fills an array state' @('--set', 'start = 5 (m)') `
            '0,5,5,10,10,15'
        Check-Initial 'IcArr' 'an element is cut on its own' `
            @('--set', 'detach d[2] = 7 (m)', '--set', 'start = 5 (m)') '0,5,7,10,10,15'
        Check-Initial 'IcArr' 'and without detach is refused by its index' @('--set', 'd[2] = 7 (m)') `
            @{ code = 2; says = @('d[2]: follows start', '`detach d[2] = ...;`') }
        Check-Initial 'IcArr' 'the dump writes a cut element as detach' `
            @('--set', 'detach d[2] = 7 (m)', '--dump-settings') `
            @{ code = 0; says = @('detach d[2] = 7 (m);', '// s = 3 (m); follows start') }
    }

    # SPECIFICATION 6.9.2 -- a literal as a wire source. LitWire drives all five
    # spellings (bare literals taking the site's unit, a suffixed literal, a
    # negative one, one fanned out to two destinations, and one folded down a
    # two-hop chain into a child composite), so the recorded column is 16
    # exactly. The suffixed values are declared in `(mm/s^2)` and read in
    # `(m/s^2)`: lose the fold and the answer moves by a factor of a thousand,
    # not by a rounding error.
    if ($emitDirs.ContainsKey('LitWire')) {
        $lwDir = $emitDirs['LitWire']
        Push-Location $lwDir
        & '.\build\release\bin\LitWire.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $worst = [double]::PositiveInfinity
        $csv = Join-Path $lwDir 'litwire.csv'
        if ($ran -and (Test-Path $csv)) {
            $worst = 0.0
            foreach ($line in (Get-Content $csv | Select-Object -Skip 1)) {
                if (-not $line) { continue }
                $err = [Math]::Abs([double]($line -split ',')[1] - 16.0)
                if ($err -gt $worst) { $worst = $err }
            }
        }
        if ($worst -lt 1e-12) {
            Write-Host ("ok   build/emit/LitWire : literals on wires fold, convert " +
                        "and fan out") -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/LitWire : expected 16 m/s^2, off by " + $worst) `
                -ForegroundColor Red
            $script:fail++
        }
    }

    # RecSet is the record-settings model (SPEC 6.2c). Three axes are driven by
    # three DIFFERENT ramps through three DIFFERENT gains into three DIFFERENT
    # limits, so no two columns are interchangeable and each has its own closed
    # form:
    #
    #   src.a = { t, 2t, 3t }              gain = { 1.0, 0.5, 2.0 }
    #   x = min(1.0 * 1t, 1.0) = min( t, 1.0)
    #   y = min(0.5 * 2t, 2.0) = min( t, 2.0)
    #   z = min(2.0 * 3t, 1.5) = min(6t, 1.5)
    #
    # A fourth column asserts NESTED record settings, where the leaf walk has to
    # recurse and a unit argument has to thread down two levels.
    #
    # That shape is the point. A leaf walk that read `gain.x` for all three axes,
    # or `limit.x` for all three, would still produce a well-formed CSV that a
    # golden diff would accept on -Update; these numbers refuse it.
    #
    # The z column carries two more assertions on its own. Its limit is declared
    # `3000.0 (mm/s^2)` against an (m/s^2) site, so a leaf converts on its own
    # like a record wire's field does; and recset.se-sim then overrides
    # `cue.limit.z` to 1.5, which is the leaf-addressed override channel. Drop
    # the conversion and the default is 3000 (never saturating); drop the
    # override and it is 3. Only both working gives min(6t, 1.5).
    if ($emitDirs.ContainsKey('RecSet')) {
        $rsDir = $emitDirs['RecSet']
        Push-Location $rsDir
        & '.\build\release\bin\RecSet.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $worst = [double]::PositiveInfinity
        $csv = Join-Path $rsDir 'recset.csv'
        if ($ran -and (Test-Path $csv)) {
            $worst = 0.0
            foreach ($line in (Get-Content $csv | Select-Object -Skip 1)) {
                if (-not $line) { continue }
                $c = $line -split ','
                $t = [double]$c[0]
                $errs = @([Math]::Abs([double]$c[1] - [Math]::Min($t, 1.0)),
                          [Math]::Abs([double]$c[2] - [Math]::Min($t, 2.0)),
                          [Math]::Abs([double]$c[3] - [Math]::Min(6.0 * $t, 1.5)),
                          # The nested-record column. Six leaves, each weighted
                          # by its own power of ten, so this ONE number names
                          # every one of them: 1 + 20 + 300 + 4000 + 50000 +
                          # 600000. Two leaves swapped, `lo` and `hi` flattened
                          # into each other, or the nested unit argument not
                          # threaded through Span into Vec3 (which would leave
                          # hi.z at 6000 rather than 6) all move it by at least
                          # 9 -- far outside any rounding.
                          [Math]::Abs([double]$c[4] - 654321.0))
                foreach ($e in $errs) { if ($e -gt $worst) { $worst = $e } }
            }
        }
        # The state is t' = 1, which rk4 integrates exactly, so the only error
        # here is the recorder's %.9g. The nested column is near 654321, where
        # nine significant figures resolve about 1e-3; the ramp columns resolve
        # about 1e-9. The failures this guards against are all O(1) or larger --
        # a wrong leaf, a dropped conversion, a missed override -- so the bound
        # is set by the file's precision and not by how tight it could be.
        if ($worst -lt 1e-3) {
            Write-Host ("ok   build/emit/RecSet : per-axis record settings match their " +
                        "closed forms, max error " + $worst.ToString('E2')) -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/RecSet : max error " + $worst) -ForegroundColor Red
            $script:fail++
        }
    }

    # SPECIFICATION 5.2a / 13.5 -- enumerated types, recorded. See
    # tests/emit/lib/enums/Rig.se. The IC override starts the device at
    # CONNECTING (1); next() climbs to CONNECTED (2) and, three ticks in,
    # drops to the Rig's `on_fault` (FAULT, 15) through a whole-enum flow-down
    # copy. Every column that carries the link -- the state, the output, the
    # watcher's int, its record field and the root output -- must read the
    # same sequence, `up` must be 1 exactly while CONNECTED, and an enum column
    # must be headed by its enum where a unit would go. Exact integers: an
    # enum column is never a rounding question.
    # SPECIFICATION 6.4c / 9.6 -- finite states. See tests/emit/lib/fsm/Finite.se
    # for the four leaves; each column has a closed form at a 10 ms step:
    #   w_clutch, locked   50 t until the lock, whose row still reads unlocked
    #                      within 3 of 100; every row after it reads locked at
    #                      EXACTLY 100, which only next()'s snap can produce
    #   integ.y            t^2/2 to t = 0.5, t^2 - 0.125 after -- exact under rk4
    #                      only if the gearbox is re-evaluated at the stages,
    #                      which is the claim that a finite state does not hold
    #   pi.u               3 to t = 1, 3 + 2 (t - 1) after: bumpless, and preset
    #                      once on entry, not on every AUTO tick
    #   range, gear        range 0 to t = 0.5 and 1 after; gear 1 at t = 0, 3
    #                      to t = 0.51, 0 after -- one tick behind the range,
    #                      because next() reads the tick-entry value
    if ($emitDirs.ContainsKey('Finite')) {
        $fnDir = $emitDirs['Finite']
        Push-Location $fnDir
        & '.\build\release\bin\Finite.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $csv = Join-Path $fnDir 'finite.csv'
        $why = 'did not run'
        $worst = 0.0
        if ($ran -and (Test-Path $csv)) {
            $why = ''
            $rows = @(Get-Content $csv | Select-Object -Skip 1 | Where-Object { $_ })
            $lock = -1
            for ($k = 0; $k -lt $rows.Count -and -not $why; $k++) {
                $c = $rows[$k] -split ','
                $t = [double]$c[0]
                $w = [double]$c[1]
                $locked = [int]$c[2]
                if ($lock -lt 0 -and $locked -eq 1) {
                    $lock = $k
                    $before = [double](($rows[$k - 1] -split ',')[1])
                    if ([Math]::Abs($before - 100.0) -ge 3.0) {
                        $why = "the row before the lock reads $before, not within 3 of 100"
                    }
                }
                if ($lock -ge 0) {
                    if ($locked -ne 1 -or $w -ne 100.0) { $why = "row $k after the lock reads $w, $locked" }
                } else {
                    $worst = [Math]::Max($worst, [Math]::Abs($w - 50.0 * $t))
                }
                $wy = $t * $t / 2.0
                if ($t -gt 0.5 + 1e-9) { $wy = $t * $t - 0.125 }
                $wu = 3.0
                if ($t -gt 1.0 + 1e-9) { $wu = 3.0 + 2.0 * ($t - 1.0) }
                $worst = [Math]::Max($worst, [Math]::Abs([double]$c[3] - $wy))
                $worst = [Math]::Max($worst, [Math]::Abs([double]$c[4] - $wu))
                $wr = 0
                if ($t -gt 0.5 + 1e-9) { $wr = 1 }
                $wg = 3
                if ($k -eq 0) { $wg = 1 } elseif ($t -gt 0.51 + 1e-9) { $wg = 0 }
                if ([int]$c[5] -ne $wr -or [int]$c[6] -ne $wg) {
                    $why = "row $k range/gear read " + $c[5] + "/" + $c[6] + ", want $wr/$wg"
                }
            }
            if (-not $why -and $lock -lt 0) { $why = 'the clutch never locked' }
            if (-not $why -and $worst -ge 1e-9) { $why = 'max error ' + $worst }
        }
        if (-not $why) {
            Write-Host ("ok   build/emit/Finite : the jump snaps in its tick, a finite state " +
                        "does not hold its node, a preset fires once, jumps are " +
                        "buffered, max error " + $worst.ToString('E2')) -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/Finite : " + $why) -ForegroundColor Red
            $script:fail++
        }
    }

    # SPECIFICATION 8.3a -- output groups. See tests/emit/lib/ogrp/Ogrp.se:
    # three copies of a loop that one output() per gear would close
    # algebraically. Two named groups, a group plus output default(), and the
    # split composite must give IDENTICAL speeds on every row, since all three
    # evaluate the same expressions in the same order; and the speed must be
    # 10 (1 - exp(-36 t)), the loop's closed form (w_ref / ratio, and
    # J / (ratio^2 gain) = 1/36 s), to the CSV's nine figures.
    if ($emitDirs.ContainsKey('Ogrp')) {
        $ogDir = $emitDirs['Ogrp']
        Push-Location $ogDir
        & '.\build\release\bin\Ogrp.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $csv = Join-Path $ogDir 'ogrp.csv'
        $why = 'did not run'
        $worst = 0.0
        if ($ran -and (Test-Path $csv)) {
            $why = ''
            $rows = @(Get-Content $csv | Select-Object -Skip 1 | Where-Object { $_ })
            if ($rows.Count -ne 501) { $why = "$($rows.Count) rows, not 501" }
            for ($k = 0; $k -lt $rows.Count -and -not $why; $k++) {
                $c = $rows[$k] -split ','
                if ($c[1] -ne $c[2] -or $c[1] -ne $c[3]) {
                    $why = "row $k differs: " + $c[1] + ', ' + $c[2] + ', ' + $c[3]
                }
                $w = 10.0 * (1.0 - [Math]::Exp(-36.0 * [double]$c[0]))
                $worst = [Math]::Max($worst, [Math]::Abs([double]$c[1] - $w))
            }
            if (-not $why -and $worst -ge 1e-6) { $why = 'max error ' + $worst }
        }
        if (-not $why) {
            Write-Host ("ok   build/emit/Ogrp : output groups break the false loop, named, " +
                        "with the default, and split agree exactly, max error " +
                        $worst.ToString('E2')) -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/Ogrp : " + $why) -ForegroundColor Red
            $script:fail++
        }
    }

    if ($emitDirs.ContainsKey('Enums')) {
        $enDir = $emitDirs['Enums']
        Push-Location $enDir
        & '.\build\release\bin\Enums.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $csv = Join-Path $enDir 'enums.csv'
        $why = 'did not run'
        if ($ran -and (Test-Path $csv)) {
            $why = ''
            $lines = @(Get-Content $csv)
            $wantHead = 'time (s),dev.state.link [enums.LinkState],dev.out.link [enums.LinkState],' +
                        'w.code [-],w.up [-],w.st.link [enums.LinkState],link [enums.LinkState]'
            if ($lines[0] -ne $wantHead) { $why = 'header is ' + $lines[0] }
            $want = @(1, 2, 2, 2, 15, 15, 15)
            if (-not $why -and $lines.Count -ne $want.Count + 1) {
                $why = 'expected ' + $want.Count + ' rows, got ' + ($lines.Count - 1)
            }
            for ($k = 0; -not $why -and $k -lt $want.Count; $k++) {
                $c = $lines[$k + 1] -split ','
                $up = 0
                if ($want[$k] -eq 2) { $up = 1 }
                foreach ($j in @(1, 2, 3, 5, 6)) {
                    if ([int]$c[$j] -ne $want[$k]) { $why = "row $k column $j reads " + $c[$j] }
                }
                if (-not $why -and [int]$c[4] -ne $up) { $why = "row $k up reads " + $c[4] }
            }
        }
        if (-not $why) {
            Write-Host ("ok   build/emit/Enums : an enum IC override, flow-down copy, port, " +
                        "record field and root output all record as their values") -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/Enums : " + $why) -ForegroundColor Red
            $script:fail++
        }
    }

    # SPECIFICATION 5.1a -- buffers. On step k, src stages min(k mod 9, 6) bytes
    # k, k+1, ... in a buffer(6) var, and output() copies the var to its output,
    # so the output lags the var by one row (registered, as a device reader is).
    # peek reads it directly and sees capacity 6; thru clips it to 3 through a
    # composite whose ports declare no capacity, and tail sees capacity 3. Every
    # buffer column is a size.
    if ($emitDirs.ContainsKey('Buf')) {
        $bDir = $emitDirs['Buf']
        Push-Location $bDir
        & '.\build\release\bin\Buf.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $csv = Join-Path $bDir 'buf.csv'
        $why = 'did not run'
        if ($ran -and (Test-Path $csv)) {
            $why = ''
            $lines = @(Get-Content $csv)
            $wantHead = 'time (s),src.data [buffer(6)],src.var.rx [buffer(6)],thru.q [buffer],' +
                        'peek.first [-],peek.cap [-],tail.n [-],tail.cap [-],thru.c.clipped [-]'
            if ($lines[0] -ne $wantHead) { $why = 'header is ' + $lines[0] }
            if (-not $why -and $lines.Count -ne 14) { $why = 'expected 13 rows, got ' + ($lines.Count - 1) }
            for ($r = 0; -not $why -and $r -lt 13; $r++) {
                $v = [Math]::Min($r % 9, 6)
                $d = 0
                if ($r -gt 0) { $d = [Math]::Min(($r - 1) % 9, 6) }
                $first = -1
                if ($d -gt 0) { $first = $r - 1 }
                $clip = 0
                if ($d -gt 3) { $clip = 1 }
                $want = @($d, $v, [Math]::Min($d, 3), $first, 6, [Math]::Min($d, 3), 3, $clip)
                $c = $lines[$r + 1] -split ','
                for ($j = 0; -not $why -and $j -lt $want.Count; $j++) {
                    if ([int]$c[$j + 1] -ne $want[$j]) {
                        $why = "row $r column $($j + 1) reads " + $c[$j + 1] + ", want " + $want[$j]
                    }
                }
            }
        }
        if (-not $why) {
            Write-Host ("ok   build/emit/Buf : buffers copy their size, fan out, clip through a " +
                        "composite, and record as sizes") -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/Buf : " + $why) -ForegroundColor Red
            $script:fail++
        }
    }

    # ChainChk is the wire-chain model (SPEC 6.9.2). One statement,
    #
    #     src --> sq --> off --> dbl, self.tap;
    #
    # carries a four-node chain and a fan-out on the last hop, and the three
    # stages do not commute:
    #
    #   src.y = t   sq.y = t^2   off.y = t^2 + 10   dbl.y = 2*off.y
    #
    # Column 1 is dbl.y. Column 2 is mark.y, which is whatever the comma
    # delivered plus 1000 -- read through a node of its own, because recording
    # off.y would have proved nothing: off.y is what it is however the comma
    # was attached. Order the chain wrongly and column 1 reads 2*(t+10)^2, 288
    # rather than 28 at t = 2; attach the comma one arrow earlier and column 2
    # is low by 10; attach it after dbl and column 2 is high by t^2 + 10. None
    # of those is a rounding difference, so this refuses a golden file that a
    # -Update would otherwise have accepted.
    if ($emitDirs.ContainsKey('ChainChk')) {
        $ccDir = $emitDirs['ChainChk']
        Push-Location $ccDir
        & '.\build\release\bin\ChainChk.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $worst = [double]::PositiveInfinity
        $csv = Join-Path $ccDir 'chain.csv'
        if ($ran -and (Test-Path $csv)) {
            $worst = 0.0
            foreach ($line in (Get-Content $csv | Select-Object -Skip 1)) {
                if (-not $line) { continue }
                $c = $line -split ','
                $t = [double]$c[0]
                $off = $t * $t + 10.0
                $errs = @([Math]::Abs([double]$c[1] - 2.0 * $off),
                          [Math]::Abs([double]$c[2] - ($off + 1000.0)))
                foreach ($e in $errs) { if ($e -gt $worst) { $worst = $e } }
            }
        }
        # t' = 1, which rk4 integrates exactly, so the only error is the
        # recorder's %.9g. The mark column sits near 1014, where nine
        # significant figures resolve about 1e-5. Every failure this guards
        # against is 10 or larger -- a misordered chain, a comma on the wrong
        # arrow -- so the bound is set by the file's precision and not by how
        # tight it could be.
        if ($worst -lt 1e-4) {
            Write-Host ("ok   build/emit/ChainChk : the chain and its last-hop fan-out " +
                        "match their closed forms, max error " + $worst.ToString('E2')) `
                -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/ChainChk : max error " + $worst) -ForegroundColor Red
            $script:fail++
        }
    }

    # Contract checks (SPECIFICATION 10.6). The model in tests/emit/lib/contract
    # makes six contracts about itself. Three hold for the whole run and three
    # fail on a schedule that is closed form, so every number below is derived
    # rather than recorded:
    #
    #   q is unit-norm      fails at EVERY evaluation. 16 output passes (ticks
    #                       0..15) plus 15 integrations of 4 rk4 stages = 76.
    #   t in [0, 0.0102]    fails on the trial states past the window: 3 from
    #                       tick 10's integration and 4 from each of ticks
    #                       11..14, so 3 + 16 = 19.
    #   reaches tick 15     the halting form, once, and it ends the run there.
    #
    # The three that HOLD are as much of the assertion as the three that fail. A
    # satisfied contract must leave nothing whatever in the log, and that is
    # what the silence check below refuses to let regress; without it the log
    # would fill with contracts that are working.
    #
    # Two properties here are ones no other case in the suite would catch. The
    # THROTTLE: five reports and then a count, because 76 identical lines bury
    # the first one, which is the only one that locates the cause. And the
    # MINOR-STEP instant: the window's upper end sits between two ticks, so the
    # first failure is reported at t = 0.0105 -- proof that a contract in a pure
    # method sees the solver's clock and not the tick's.
    if ($emitDirs.ContainsKey('Contract')) {
        $ctDir = $emitDirs['Contract']
        Push-Location $ctDir
        & '.\build\release\bin\Contract.exe' 2>&1 | Out-Null
        $ctCode = $LASTEXITCODE
        Pop-Location

        $bad = @()
        # A violated contract must fail the RUN. This is what lets a contract be
        # a test oracle instead of something a harness has to go grepping for.
        if ($ctCode -ne 1) { $bad += "exit code $ctCode, expected 1" }

        $ctLog = Join-Path $ctDir 'contract.log'
        if (-not (Test-Path $ctLog)) {
            $bad += 'no contract.log was written'
        } else {
            # -Encoding UTF8 for the manifest's reason: the file is written
            # BOM-less and 5.1 would otherwise decode it as the ANSI codepage.
            $ctLines = @(Get-Content -Encoding UTF8 $ctLog)

            $rep = @($ctLines | Where-Object {
                $_.Contains('contract failed: q is unit-norm; got 1.05') })
            if ($rep.Count -ne 5) {
                $bad += "$($rep.Count) reports for the always-failing contract, expected 5"
            } elseif (-not ($rep[0].Contains('error w: ') -and
                            $rep[0].Contains('|err| 0.05 > tol 1e-09') -and
                            $rep[0].Contains('(contract.Contract#Watch, tick 0)'))) {
                # The report has to carry the path, the type, the values AND the
                # bound. A report that only says a contract failed is the thing
                # this feature exists to replace.
                $bad += "the report is missing part of its detail: $($rep[0])"
            }
            $sup = @($ctLines | Where-Object {
                $_.Contains('q is unit-norm; further reports suppressed') })
            if ($sup.Count -ne 1) { $bad += "$($sup.Count) suppression notices, expected 1" }

            foreach ($quiet in @('k is finite', 'k is positive', 't does not run backwards')) {
                if (@($ctLines | Where-Object { $_.Contains($quiet) }).Count -ne 0) {
                    $bad += "a satisfied contract was reported: $quiet"
                }
            }

            $want = @(
                '3 contract(s) violated',
                'w: q is unit-norm -- 76 time(s), first at t = 0 s (tick 0)',
                'w: t is within the checked window -- 19 time(s), first at t = 0.0105 s (tick 10)',
                'w: the run reaches tick 15 -- 1 time(s), first at t = 0.015 s (tick 15)',
                'run error: contract failed: the run reaches tick 15')
            foreach ($w in $want) {
                if (@($ctLines | Where-Object { $_.Contains($w) }).Count -ne 1) {
                    $bad += "missing from the summary: $w"
                }
            }
        }

        if ($bad.Count -eq 0) {
            Write-Host ("ok   build/emit/Contract : contracts report path, values and " +
                        "bound, throttle at five, and fail the run") -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/Contract : " + ($bad -join '; ')) -ForegroundColor Red
            $script:fail++
        }
    }

    # ArrSt is the array-state model (SPEC 6.4a): three independent decays in
    # ONE continuous array state, a scalar continuous state beside them in the
    # same block, a discrete array state used as a shift register, and a scalar
    # discrete state that stays in `dis`. All four have exact closed forms, so
    # the dynamic lowering of SPEC 15.5a is checked on arithmetic and not on
    # shape:
    #
    #   x[i](t) = x[i](0) * exp(-(i+1) t)     x[1](0) = 2, from an element IC
    #   total   = 0                            a scalar state that never moves
    #   h[i][k] = k - 1 - i                    the shift register, k >= i + 1
    #   tick    = k
    #
    # The x[1] column is the one that matters most: it is the only value in the
    # suite that a per-element initial condition (SPEC 13.4) can move, and it
    # would read 1 rather than 2 if the override were dropped or landed on the
    # wrong slot.
    if ($emitDirs.ContainsKey('ArrSt')) {
        $asDir = $emitDirs['ArrSt']
        Push-Location $asDir
        & '.\build\release\bin\ArrSt.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $worst = 0.0
        $csv = Join-Path $asDir 'arrst.csv'
        if ($ran -and (Test-Path $csv)) {
            $rows = Get-Content $csv | Select-Object -Skip 1
            foreach ($line in $rows) {
                if (-not $line) { continue }
                $c = $line -split ','
                $t = [double]$c[0]
                $k = [Math]::Round($t / 0.001)
                $x0 = [Math]::Exp(-1.0 * $t)
                $x1 = 2.0 * [Math]::Exp(-2.0 * $t)
                $x2 = [Math]::Exp(-3.0 * $t)
                # The shift register holds nothing until it has been fed.
                $h0 = if ($k -ge 1) { $k - 1 } else { 0 }
                $h2 = if ($k -ge 3) { $k - 3 } else { 0 }
                $errs = @([Math]::Abs([double]$c[1] - $x0),
                          [Math]::Abs([double]$c[2] - $x1),
                          [Math]::Abs([double]$c[3] - $x2),
                          [Math]::Abs([double]$c[4]),
                          [Math]::Abs([double]$c[5] - $h0),
                          [Math]::Abs([double]$c[6] - $h2),
                          [Math]::Abs([double]$c[7] - $k),
                          [Math]::Abs([double]$c[8] - ($x0 + $x1 + $x2)),
                          [Math]::Abs([double]$c[9] - $h2))
                foreach ($err in $errs) { if ($err -gt $worst) { $worst = $err } }
            }
        } else {
            $worst = [double]::PositiveInfinity
        }
        # The recorder writes %.9g, so a tick index near 2000 resolves to about
        # 1e-6 in the file. rk4's own error on these decays is nearer 1e-12.
        if ($worst -lt 1e-6) {
            Write-Host ("ok   build/emit/ArrSt : array states match their closed forms, max error " +
                        $worst.ToString('E2')) -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/ArrSt : max error " + $worst) -ForegroundColor Red
            $script:fail++
        }
    }

    # SPEC 14.1 -- the generated exe takes a settings source from its command
    # line. Run AFTER the closed-form check above, because it rewrites
    # arrst.csv. Doubling k0 doubles every decay rate, and an element IC
    # loaded at run time lands beside the one the .settings file gave:
    #
    #   x[0] = exp(-2 t)     x[1] = 2 exp(-4 t)     x[2] = 4 exp(-6 t)
    #
    # x[2] is the one that matters: no file in the suite moves it, so it reads
    # exp(-6 t) only if the --set reached the right slot of the right block.
    if ($emitDirs.ContainsKey('ArrSt')) {
        $asDir = $emitDirs['ArrSt']
        Push-Location $asDir
        & '.\build\release\bin\ArrSt.exe' --set 'k0 = 2 (1/s)' --set 'x[2] = 4' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $worst = 0.0
        $csv = Join-Path $asDir 'arrst.csv'
        if ($ran -and (Test-Path $csv)) {
            foreach ($line in (Get-Content $csv | Select-Object -Skip 1)) {
                if (-not $line) { continue }
                $c = $line -split ','
                $t = [double]$c[0]
                $errs = @([Math]::Abs([double]$c[1] - [Math]::Exp(-2.0 * $t)),
                          [Math]::Abs([double]$c[2] - 2.0 * [Math]::Exp(-4.0 * $t)),
                          [Math]::Abs([double]$c[3] - 4.0 * [Math]::Exp(-6.0 * $t)))
                foreach ($err in $errs) { if ($err -gt $worst) { $worst = $err } }
            }
        } else {
            $worst = [double]::PositiveInfinity
        }
        if ($worst -lt 1e-6) {
            Write-Host ("ok   build/emit/ArrSt --set : a run-time setting and element IC move the run, max error " +
                        $worst.ToString('E2')) -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/ArrSt --set : max error " + $worst) -ForegroundColor Red
            $script:fail++
        }
    }

    # SPEC 14.1 -- what each model reports it would run with. The recorded
    # files are written by hand (an -Update run does not compile), and each is
    # a model's whole configuration surface: a row that appears, vanishes or
    # changes unit here is a change to what a settings file may say.
    foreach ($d in @(@{ name = 'drivetrain'; exe = 'Drivetrain'; file = 'Drivetrain.dump' },
                     @{ name = 'ArrSt';      exe = 'ArrSt';      file = 'ArrSt.dump' },
                     @{ name = 'Finite';     exe = 'Finite';     file = 'Finite.dump' })) {
        if (-not $emitDirs.ContainsKey($d.name)) { continue }
        Push-Location $emitDirs[$d.name]
        $dump = ((& (".\build\release\bin\" + $d.exe + ".exe") --dump-settings) -join "`n") + "`n"
        Pop-Location
        Compare-Text ("build/emit/" + $d.name + " --dump-settings") `
                     (Join-Path $root ("tests\emit\" + $d.file)) $dump
    }

    # A refused source stops the exe before it runs, with the reason. One case
    # per kind of refusal that only a compiled model can find: an index past
    # an extent configuration computed, and an enumerator the type lacks.
    $refusals = @(
        @{ name = 'ArrSt';  exe = 'ArrSt';  arg = 'x[7] = 1';
           want = 'ArrSt: x[7] is past the configured extent (3 elements)' },
        @{ name = 'ArrSt';  exe = 'ArrSt';  arg = 'n = 2.5';
           want = 'ArrSt: --set:1: n: lossy conversion to an `int` target: the value is 2.5' },
        @{ name = 'Finite'; exe = 'Finite'; arg = 'tx.range = PARK';
           want = 'Finite: --set:1: tx.range: `PARK` is not an enumerator of fsm.Finite#Range; it has DRIVE, NEUTRAL' }
    )
    foreach ($r in $refusals) {
        if (-not $emitDirs.ContainsKey($r.name)) { continue }
        Push-Location $emitDirs[$r.name]
        # ToString() per line: PowerShell 5.1 wraps a native stderr line in an
        # ErrorRecord, and Out-String would print the wrapper too.
        $said = ((& (".\build\release\bin\" + $r.exe + ".exe") --set $r.arg 2>&1 |
                  ForEach-Object { $_.ToString() }) -join "`n").Trim()
        $code = $LASTEXITCODE
        Pop-Location
        if ($code -eq 2 -and $said -eq $r.want) {
            Write-Host ("ok   build/emit/" + $r.name + " --set '" + $r.arg + "' : refused, exit 2") -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/" + $r.name + " --set '" + $r.arg + "' : exit $code") -ForegroundColor Red
            Write-Host ("    want: " + $r.want) -ForegroundColor DarkGray
            Write-Host ("    got : " + $said) -ForegroundColor Yellow
            $script:fail++
        }
    }

    # SPEC 13.1, 13.2 -- a sim that includes two files with a third beneath
    # both, and gives no duration: the program asks for one. A file handed to
    # it at run time includes others the same way, and may not say another
    # root, step or solver than the program was generated for.
    if ($emitDirs.ContainsKey('Inc')) {
        Push-Location $emitDirs['Inc']
        $exe = '.\build\release\bin\Inc.exe'
        $files = @{ bare   = 'k = 3;'
                    root   = 'sim A { sim.root = decay.Other; }'
                    step   = 'sim A { sim.step = 2 (ms); }'
                    solver = 'sim A { sim.solver = euler; }'
                    late   = 'sim A { k = 3; include "part.se-sim"; }'
                    ring   = 'sim A { include "ring.se-sim"; }'
                    part   = 'sim A { k = 2; record { -out.value; } }'
                    good   = 'sim A { include "part.se-sim"; sim.duration = 0.2 (s); }' }
        foreach ($f in $files.Keys) {
            [IO.File]::WriteAllText((Join-Path (Get-Location) ($f + '.se-sim')), $files[$f] + "`n")
        }
        $bad = ''
        foreach ($c in @(
            @{ a = @();                              want = 'Inc: how long to run? The sim gives no sim.duration: give one with --duration, as --duration 20s' },
            @{ a = @('--settings', 'bare.se-sim');   want = 'Inc: bare.se-sim:1: expected `sim Name {`: a file is a whole sim (section 13)' },
            @{ a = @('--settings', 'root.se-sim');   want = 'Inc: root.se-sim:1: sim.root: `decay.Other`, and this program was generated for `decay.Decay`: it cannot run another model (section 13.2)' },
            @{ a = @('--settings', 'step.se-sim');   want = 'Inc: step.se-sim:1: sim.step: the step is 0.002 s here, and this program was generated for 0.001 s: generate it again to change the step (section 13.2)' },
            @{ a = @('--settings', 'solver.se-sim'); want = 'Inc: solver.se-sim:1: sim.solver: `euler`, and this program was generated for `rk4`: generate it again to change the solver (section 13.2)' },
            @{ a = @('--settings', 'late.se-sim');   want = "Inc: late.se-sim:1: an ``include`` comes before the file's own lines (section 13.2)" },
            @{ a = @('--settings', 'ring.se-sim');   want = 'Inc: ring.se-sim:1: `ring.se-sim` includes itself' })) {
            $a = $c.a
            $said = ((& $exe @a 2>&1 | ForEach-Object { $_.ToString() }) -join "`n").Trim()
            $code = $LASTEXITCODE
            if (-not $bad -and ($code -ne 2 -or $said -ne $c.want)) { $bad = "[$a] exits $code with [$said], not [$($c.want)]" }
        }
        foreach ($c in @(
            @{ a = @('--duration', '0.2');         rows = 4; head = 'time (s),x [-],out.value [-],out.remaining [s]'; x = [Math]::Exp(-1.4) },
            @{ a = @('--settings', 'good.se-sim'); rows = 4; head = 'time (s),x [-],out.remaining [s]';               x = [Math]::Exp(-0.4) },
            @{ a = @('--duration', '0');           rows = 2; head = 'time (s),x [-],out.value [-],out.remaining [s]'; x = 1.0 })) {
            if (Test-Path 'right.csv') { Remove-Item 'right.csv' }
            $a = $c.a
            & $exe @a 2>&1 | Out-Null
            $code = $LASTEXITCODE
            $csv = if (Test-Path 'right.csv') { @(Get-Content 'right.csv') } else { @('', ',nan') }
            $x = [double]$csv[-1].Split(',')[1]
            if (-not $bad -and ($code -ne 0 -or $csv.Count -ne $c.rows -or $csv[0] -ne $c.head -or -not ([Math]::Abs($x - $c.x) -lt 1e-6))) {
                $bad = "[$a] exits $code with $($csv.Count) lines, [$($csv[0])], x = $x"
            }
        }
        Pop-Location
        if (-not $bad) {
            Write-Host "ok   build/emit/Inc : includes layer in order, no duration asks for one, and another root, step or solver is refused" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/Inc : " + $bad) -ForegroundColor Red
            $script:fail++
        }
    }

    # SPEC 9.4 -- pacing is the host's, and the example host takes it from its
    # command line. A frame that is not a whole number of steps is refused
    # before the run starts. A paced run takes its model time in wall time,
    # says so in the summary, and records a real utilization; the same model
    # without the flag (every other drivetrain run in this suite) is batch.
    if ($emitDirs.ContainsKey('drivetrain')) {
        Push-Location $emitDirs['drivetrain']
        $said = ((& '.\build\release\bin\Drivetrain.exe' --realtime '1.5 (ms)' 2>&1 |
                  ForEach-Object { $_.ToString() }) -join "`n").Trim()
        $code = $LASTEXITCODE
        $want = 'Drivetrain: --realtime 1.5 (ms) is not a whole number of 0.001 s steps'
        if ($code -eq 2 -and $said -eq $want) {
            Write-Host "ok   build/emit/drivetrain --realtime '1.5 (ms)' : refused, exit 2" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL build/emit/drivetrain --realtime '1.5 (ms)' : exit $code" -ForegroundColor Red
            Write-Host ("    want: " + $want) -ForegroundColor DarkGray
            Write-Host ("    got : " + $said) -ForegroundColor Yellow
            $script:fail++
        }

        $clock = [Diagnostics.Stopwatch]::StartNew()
        $said = ((& '.\build\release\bin\Drivetrain.exe' --realtime '10 (ms)' 2>&1 |
                  ForEach-Object { $_.ToString() }) -join "`n")
        $code = $LASTEXITCODE
        $clock.Stop()
        $util = 0.0
        $rows = @(Import-Csv 'drivetrain.csv')
        foreach ($row in $rows) {
            foreach ($prop in $row.PSObject.Properties) {
                if ($prop.Name -like 'sim.utilization*') { $util = [Math]::Max($util, [double]$prop.Value) }
            }
        }
        $secs = $clock.Elapsed.TotalSeconds
        if ($code -eq 0 -and $secs -ge 4.9 -and $said -match 'realtime: 500 frames' -and $util -gt 0.0) {
            Write-Host ("ok   build/emit/drivetrain --realtime '10 (ms)' : 5 s of model time in " +
                        $secs.ToString('F2') + " s, 500 frames, utilization recorded") -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/drivetrain --realtime '10 (ms)' : exit $code, " +
                        $secs.ToString('F2') + " s, max utilization $util") -ForegroundColor Red
            Write-Host ("    said: " + $said) -ForegroundColor Yellow
            $script:fail++
        }
        Pop-Location
    }

    # SPEC 13.3, 14.1 -- a run assembled from a list of settings files, left to
    # right, the way a user writes it: a baseline of channels, then a file that
    # turns one off and moves the rate. The list is given comma-separated in
    # one argument, as cmd and bash pass it; PowerShell's array form arrives
    # as separate arguments, which the exe takes the same way.
    if ($emitDirs.ContainsKey('drivetrain')) {
        Push-Location $emitDirs['drivetrain']
        [IO.File]::WriteAllText((Join-Path (Get-Location) 'base.se-sim'),
            "sim Base { record { clear; file = `"layered.csv`"; whl.omega; tc.out.torque_cut; ground_speed; } }`n")
        [IO.File]::WriteAllText((Join-Path (Get-Location) 'off.se-sim'),
            "sim Off { record { -whl.state.omega; every = 100; } }`n")
        & '.\build\release\bin\Drivetrain.exe' --settings 'base.se-sim, off.se-sim' 2>&1 | Out-Null
        $code = $LASTEXITCODE
        $lines = @(Get-Content 'layered.csv' -ErrorAction SilentlyContinue)
        $want = 'time (s),tc.out.torque_cut [N*m],ground_speed [m/s]'
        if ($code -eq 0 -and $lines.Count -eq 52 -and $lines[0] -eq $want) {
            Write-Host "ok   build/emit/drivetrain --settings 'base.se-sim, off.se-sim' : layered, left to right" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/drivetrain --settings 'base.se-sim, off.se-sim' : exit $code, " +
                        $lines.Count + " lines") -ForegroundColor Red
            if ($lines.Count) { Write-Host ("    header: " + $lines[0]) -ForegroundColor Yellow }
            $script:fail++
        }

        # --duration is shorthand for `sim.duration = ...;`: a one-second run at
        # the sim's 100 Hz in the file is 101 rows and the header. A length
        # that is not a whole number of steps is refused before the run.
        & '.\build\release\bin\Drivetrain.exe' --duration 1s 2>&1 | Out-Null
        $code = $LASTEXITCODE
        $lines = @(Get-Content 'drivetrain.csv' -ErrorAction SilentlyContinue)
        $said = ((& '.\build\release\bin\Drivetrain.exe' --duration '1.0005 (s)' 2>&1 |
                  ForEach-Object { $_.ToString() }) -join "`n").Trim()
        $code2 = $LASTEXITCODE
        $want = 'Drivetrain: --duration:1: sim.duration: not a whole number of base steps; the step is 0.001 s (section 13.1)'
        if ($code -eq 0 -and $lines.Count -eq 102 -and $code2 -eq 2 -and $said -eq $want) {
            Write-Host "ok   build/emit/drivetrain --duration 1s : the run is one second long" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/drivetrain --duration : exit $code, " + $lines.Count +
                        " lines; refused with exit $code2") -ForegroundColor Red
            Write-Host ("    want: " + $want) -ForegroundColor DarkGray
            Write-Host ("    got : " + $said) -ForegroundColor Yellow
            $script:fail++
        }

        # The menu is a sim file: saved, loaded back, it lists the same.
        $menu = ((& '.\build\release\bin\Drivetrain.exe' --list-signals) -join "`n") + "`n"
        [IO.File]::WriteAllText((Join-Path (Get-Location) 'menu.se-sim'), $menu)
        $again = ((& '.\build\release\bin\Drivetrain.exe' --settings menu.se-sim --list-signals) -join "`n") + "`n"
        if ($menu -eq $again -and $menu -match '(?m)^        // whl\.drive_torque;' -and $menu -match '(?m)^        whl\.state\.omega;') {
            Write-Host "ok   build/emit/drivetrain --list-signals : the menu loads back to itself" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL build/emit/drivetrain --list-signals : the menu does not read back" -ForegroundColor Red
            Write-Host $menu
            $script:fail++
        }
        Pop-Location
    }

    # An array element is a channel by index, and an index past the extent
    # configuration settles stops the run before it starts (SPEC 13.5).
    if ($emitDirs.ContainsKey('ArrSt')) {
        Push-Location $emitDirs['ArrSt']
        $menu = ((& '.\build\release\bin\ArrSt.exe' --list-signals) -join "`n")
        [IO.File]::WriteAllText((Join-Path (Get-Location) 'past.se-sim'), "sim Past { record { state.h[5]; } }`n")
        $said = ((& '.\build\release\bin\ArrSt.exe' --settings past.se-sim 2>&1 |
                  ForEach-Object { $_.ToString() }) -join "`n").Trim()
        $code = $LASTEXITCODE
        $want = 'ArrSt: state.h[5] is past the configured extent (3 elements)'
        if ($menu -match '(?m)^        state\.x\[2\];' -and $menu -notmatch 'state\.x\[3\]' -and
            $code -eq 2 -and $said -eq $want) {
            Write-Host "ok   build/emit/ArrSt : array channels by index, at the configured extent" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL build/emit/ArrSt : array channels, exit $code" -ForegroundColor Red
            Write-Host ("    want: " + $want) -ForegroundColor DarkGray
            Write-Host ("    got : " + $said) -ForegroundColor Yellow
            $script:fail++
        }
        Pop-Location
    }

    # A record line may be a pattern (SPEC 13.5). RecWild.se-sim takes the
    # array states whole and then one element out again, so the columns are
    # the edits replayed at the extent configuration settles: three elements
    # by default, four once a setting moves `n`, and the removed one stays out
    # either way. An index on a pattern is checked against the extent as one on
    # a path is.
    if ($emitDirs.ContainsKey('RecWild')) {
        Push-Location $emitDirs['RecWild']
        $head = 'time (s),out.sum [-],out.tail [-],state.x[0] [-],state.x[2] [-],'
        $want3 = $head + 'state.total [-],state.h[0] [-],state.h[1] [-],state.h[2] [-],state.tick [-]'
        $want4 = $head + 'state.x[3] [-],state.total [-],state.h[0] [-],state.h[1] [-],state.h[2] [-],' +
                 'state.h[3] [-],state.tick [-]'
        & '.\build\release\bin\RecWild.exe' 2>&1 | Out-Null
        $got3 = if (Test-Path 'recwild.csv') { (Get-Content 'recwild.csv' -TotalCount 1) } else { '' }
        & '.\build\release\bin\RecWild.exe' --set 'n = 4' 2>&1 | Out-Null
        $got4 = if (Test-Path 'recwild.csv') { (Get-Content 'recwild.csv' -TotalCount 1) } else { '' }
        [IO.File]::WriteAllText((Join-Path (Get-Location) 'wild.se-sim'), "sim Wild { record { state.*[7]; } }`n")
        $said = ((& '.\build\release\bin\RecWild.exe' --settings wild.se-sim 2>&1 |
                  ForEach-Object { $_.ToString() }) -join "`n").Trim()
        $wantSaid = 'RecWild: state.x[7] is past the configured extent (3 elements)'
        if ($got3 -eq $want3 -and $got4 -eq $want4 -and $said -eq $wantSaid) {
            Write-Host "ok   build/emit/RecWild : patterns take arrays whole, at the configured extent" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL build/emit/RecWild : pattern columns" -ForegroundColor Red
            Write-Host ("    want: " + $want3) -ForegroundColor DarkGray
            Write-Host ("    got : " + $got3) -ForegroundColor Yellow
            Write-Host ("    want: " + $want4) -ForegroundColor DarkGray
            Write-Host ("    got : " + $got4) -ForegroundColor Yellow
            Write-Host ("    want: " + $wantSaid) -ForegroundColor DarkGray
            Write-Host ("    got : " + $said) -ForegroundColor Yellow
            $script:fail++
        }
        Pop-Location
    }

    # BwChk is the array-state feature against the case it was added for: an
    # Nth-order Butterworth as a cascade of second-order sections in ONE leaf
    # (SPEC 6.4a). The assertion is the magnitude response, which the bilinear
    # transform makes exact rather than approximate -- prewarping puts the
    # analog cutoff at wa = K*tan(pi*fc/fs), so the digital gain at f is the
    # analog gain at K*tan(pi*f/fs) and the K cancels:
    #
    #   |H(f)| = 1 / sqrt(1 + (tan(pi f/fs) / tan(pi fc/fs))^(2N))
    #
    # Both orders are checked, and the second is ODD deliberately: an odd order
    # carries a lone real pole, which is the one section that is not a
    # conjugate pair and the one place a cascade goes wrong. A section
    # miscounted, dropped, or placed at the wrong radius moves the answer by a
    # factor of two per order, so the tolerance can be tight.
    #
    # The drive is 20 Hz on a 1 kHz step and the window is the last second, so
    # it spans exactly twenty whole periods and the RMS of the samples is the
    # RMS of the wave -- no windowing error to allow for.
    if ($emitDirs.ContainsKey('BwChk')) {
        $bwDir = $emitDirs['BwChk']
        Push-Location $bwDir
        & '.\build\release\bin\BwChk.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $worst = 0.0
        $csv = Join-Path $bwDir 'bwchk.csv'
        if ($ran -and (Test-Path $csv)) {
            $ratio = [Math]::Tan([Math]::PI * 20.0 / 1000.0) /
                     [Math]::Tan([Math]::PI * 10.0 / 1000.0)
            $sum = @(0.0, 0.0, 0.0)
            $n = 0
            foreach ($line in (Get-Content $csv | Select-Object -Skip 1)) {
                if (-not $line) { continue }
                $c = $line -split ','
                $t = [double]$c[0]
                if ($t -lt 2.0 -or $t -ge 3.0) { continue }
                for ($j = 0; $j -lt 3; $j++) {
                    $v = [double]$c[$j + 1]
                    $sum[$j] += $v * $v
                }
                $n++
            }
            if ($n -eq 0) {
                $worst = [double]::PositiveInfinity
            } else {
                # The drive itself is the first column: an amplitude-1 sine, so
                # its RMS is the reference the other two are gains against.
                # One element per line, deliberately: a line break after the
                # comma inside @( ) ends the element list, and the operator
                # that follows is then applied to the ARRAY.
                $g4 = 1.0 / [Math]::Sqrt(1.0 + [Math]::Pow($ratio, 8))
                $g5 = 1.0 / [Math]::Sqrt(1.0 + [Math]::Pow($ratio, 10))
                $want = @(1.0, $g4, $g5)
                for ($j = 0; $j -lt 3; $j++) {
                    $rms = [Math]::Sqrt($sum[$j] / $n)
                    $err = [Math]::Abs($rms - $want[$j] / [Math]::Sqrt(2.0))
                    if ($err -gt $worst) { $worst = $err }
                }
            }
        } else {
            $worst = [double]::PositiveInfinity
        }
        if ($worst -lt 1e-8) {
            Write-Host ("ok   build/emit/BwChk : Butterworth matches |H(f)| at orders 4 and 5, max error " +
                        $worst.ToString('E2')) -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/BwChk : max error " + $worst) -ForegroundColor Red
            $script:fail++
        }
    }

    # ContBq drives two continuous biquads from a unit step -- same poles
    # (wn = 2 rad/s, zeta = 0.5), different numerators -- and both step
    # responses have an exact closed form. This is the check that a
    # canonical-form section actually integrates: `der.w = state.wd` is a bare
    # accessor-to-accessor write, and while value_ref got that wrong it
    # rebound the proxy instead of storing, leaving the low-pass column
    # identically zero. Nothing else in the suite writes one state accessor
    # straight into another.
    #
    #   sigma = zeta*wn = 1,  wd = wn*sqrt(1 - zeta^2) = sqrt(3)
    #   lp   4/(s^2 + 2s + 4):  1 - e^-sigma*t (cos wd t + (sigma/wd) sin wd t)
    #   hp s^2/(s^2 + 2s + 4):      e^-sigma*t (cos wd t - (sigma/wd) sin wd t)
    #
    # The second follows from the first by H_hp + H_bp + H_lp = 1, so it is a
    # derivation rather than a second magic constant. hp starts at exactly 1,
    # which is the assertion on the direct term b0.
    #
    # Columns 3-5 are ct.Biquad3 on hp's coefficients, driven by the constant
    # vector {1, 2, 3}. By linearity each axis is hp's own response scaled by
    # its component, so they are checked against 1x, 2x and 3x the SAME closed
    # form. That is what catches a cross-wired axis inside the three-axis leaf:
    # six states in one node, where `der.wdy` reading `state.wdx` compiles
    # perfectly and is off by a factor of 2 in the first row.
    if ($emitDirs.ContainsKey('ContBq')) {
        $cbDir = $emitDirs['ContBq']
        Push-Location $cbDir
        & '.\build\release\bin\ContBq.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $worst = 0.0
        $csv = Join-Path $cbDir 'contbq.csv'
        if ($ran -and (Test-Path $csv)) {
            $sigma = 1.0
            $wd    = [Math]::Sqrt(3.0)
            $rows = Get-Content $csv | Select-Object -Skip 1
            foreach ($line in $rows) {
                if (-not $line) { continue }
                $c  = $line -split ','
                $t  = [double]$c[0]
                $e  = [Math]::Exp(-$sigma * $t)
                $cs = [Math]::Cos($wd * $t)
                $sn = [Math]::Sin($wd * $t)
                $q  = ($sigma / $wd) * $sn
                $hpv  = $e * ($cs - $q)
                $errs = @([Math]::Abs([double]$c[1] - (1.0 - $e * ($cs + $q))),
                          [Math]::Abs([double]$c[2] - $hpv),
                          [Math]::Abs([double]$c[3] - (1.0 * $hpv)),
                          [Math]::Abs([double]$c[4] - (2.0 * $hpv)),
                          [Math]::Abs([double]$c[5] - (3.0 * $hpv)))
                foreach ($err in $errs) { if ($err -gt $worst) { $worst = $err } }
            }
        } else {
            $worst = [double]::PositiveInfinity
        }
        # Looser than Decay's 1e-9, for a reason that is not the solver: the
        # recorder writes %.9g and the low-pass overshoots past 1, so at that
        # magnitude the FILE resolves only about 5e-9. rk4's own error here is
        # nearer 1e-12. A wrong coefficient is O(0.1), so 1e-7 still catches it.
        if ($worst -lt 1e-7) {
            Write-Host ("ok   build/emit/ContBq : rk4 matches both step responses and all three Biquad3 axes, max error " +
                        $worst.ToString('E2')) -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/ContBq : max error " + $worst) -ForegroundColor Red
            $script:fail++
        }
    }

    # CtSrc integrates the SAME sine twice, once from se.sig.ct.Sine and once
    # from se.sig.src.Sine, and both columns have the same closed form:
    #
    #     x' = sin(2 pi t), x(0) = 0   =>   x(t) = (1 - cos(2 pi t)) / (2 pi)
    #
    # The point is the gap between them, which is what proves `sim.time()`
    # reaches the solver's minor steps (section 10.5). The ct source is in the
    # minor-step output pass, so rk4 keeps its order; the dt source has a
    # discrete state and is zero-order held, so its forcing is a staircase and the
    # error is A*h/2 = 5.0e-4 -- and that is a property of the HOLD, not of the
    # solver, so it does not shrink with a better integrator.
    #
    # Both bounds matter and they fail in opposite directions. ct < 1e-7 breaks
    # if the minor-step pass stops running continuous nodes; dt > 1e-4 breaks
    # if a held node starts seeing minor-step time, which is ZOH quietly lost
    # and which a one-sided accuracy check would happily call an improvement.
    if ($emitDirs.ContainsKey('CtSrc')) {
        $csDir = $emitDirs['CtSrc']
        Push-Location $csDir
        & '.\build\release\bin\CtSrc.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $wct = 0.0
        $wdt = 0.0
        $csv = Join-Path $csDir 'ctsrc.csv'
        if ($ran -and (Test-Path $csv)) {
            $rows = Get-Content $csv | Select-Object -Skip 1
            foreach ($line in $rows) {
                if (-not $line) { continue }
                $c   = $line -split ','
                $t   = [double]$c[0]
                $ref = (1.0 - [Math]::Cos(2.0 * [Math]::PI * $t)) / (2.0 * [Math]::PI)
                $a = [Math]::Abs([double]$c[1] - $ref)
                $b = [Math]::Abs([double]$c[2] - $ref)
                if ($a -gt $wct) { $wct = $a }
                if ($b -gt $wdt) { $wdt = $b }
            }
        } else {
            $wct = [double]::PositiveInfinity
        }
        # 1e-7 rather than rk4's own ~1e-12 for ContBq's reason: the recorder
        # writes %.9g, so at this magnitude the FILE resolves about 5e-10.
        if ($wct -lt 1e-7) {
            Write-Host ("ok   build/emit/CtSrc : the continuous source keeps rk4's order, " +
                        "max error " + $wct.ToString('E2')) -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/CtSrc : continuous source error " + $wct +
                        " -- sim.time() is not reaching the minor steps") -ForegroundColor Red
            $script:fail++
        }
        if ($wdt -gt 1e-4) {
            Write-Host ("ok   build/emit/CtSrc : the held source stays held, " +
                        "staircase error " + $wdt.ToString('E2')) -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/CtSrc : held source error " + $wdt +
                        " is too SMALL -- a held node is seeing minor-step time, " +
                        "so zero-order hold has been lost") -ForegroundColor Red
            $script:fail++
        }
    }

    # SrcChk drives all twelve se.sig.src blocks for 20 s at 1 kHz and records
    # every sample. Eight of them have an EXACT closed form and are checked
    # against it; the stochastic four are checked on the properties that define
    # them, because a hash-by-hash golden file would freeze an implementation
    # detail rather than the contract.
    #
    # ASCII only in this file, so: the periodic blocks run at 50 Hz on a 1 kHz
    # step, which is exactly 20 samples per period. That makes the normalised
    # phase u = (n * 50 / 1000) mod 1 land on an exact binary fraction, so the
    # closed forms hold at every sample with no phase ambiguity to allow for.
    if ($emitDirs.ContainsKey('SrcChk')) {
        $scDir = $emitDirs['SrcChk']
        Push-Location $scDir
        & '.\build\release\bin\SrcChk.exe' 2>&1 | Out-Null
        $ran = ($LASTEXITCODE -eq 0)
        Pop-Location
        $csv = Join-Path $scDir 'srcchk.csv'
        if ($ran -and (Test-Path $csv)) {
            $rows = Get-Content $csv | Select-Object -Skip 1
            $twoPi = 2.0 * [Math]::PI
            $worst = 0.0
            $wn = New-Object 'System.Collections.Generic.List[double]'
            $un = New-Object 'System.Collections.Generic.List[double]'
            $pn = New-Object 'System.Collections.Generic.List[double]'
            $pr = New-Object 'System.Collections.Generic.List[double]'
            $n = 0
            foreach ($line in $rows) {
                if (-not $line) { continue }
                $c = $line -split ','
                $t = [double]$c[0]
                # Normalised phase of the 50 Hz group.
                $u = ($n * 50.0 / 1000.0) % 1.0
                $tri = if ($u -lt 0.25) { 4.0 * $u }
                       elseif ($u -lt 0.75) { 2.0 - 4.0 * $u }
                       else { 4.0 * $u - 4.0 }
                # Chirp: phase is the integral of a linear sweep, restarted
                # every `sweep` seconds. kq = (f1 - f0) / (2 * sweep) = 190.
                $tc = $t % 0.5
                $errs = @(
                    [Math]::Abs([double]$c[1] - 2.5),
                    [Math]::Abs([double]$c[2] - $(if ($t -lt 0.25) { -1.0 } else { 3.0 })),
                    [Math]::Abs([double]$c[3] - (1.0 + 4.0 * $t)),
                    [Math]::Abs([double]$c[4] - 2.0 * [Math]::Sin($twoPi * $u)),
                    [Math]::Abs([double]$c[5] - $(if ($u -lt 0.25) { 1.5 } else { -1.5 })),
                    [Math]::Abs([double]$c[6] - 3.0 * $tri),
                    [Math]::Abs([double]$c[7] - (0.5 + 2.0 * $u - 1.0)),
                    [Math]::Abs([double]$c[8] -
                        [Math]::Sin($twoPi * (10.0 * $tc + 190.0 * $tc * $tc))))
                foreach ($e in $errs) { if ($e -gt $worst) { $worst = $e } }
                $wn.Add([double]$c[9]); $un.Add([double]$c[10])
                $pn.Add([double]$c[11]); $pr.Add([double]$c[12])
                $n++
            }
        } else {
            $worst = [double]::PositiveInfinity
        }

        # 1e-7 for ContBq's reason and not the solver's: the recorder writes
        # %.9g, so a value near 3 resolves only to about 5e-9 in the FILE. These
        # are closed-form evaluations with no integration error at all, so
        # anything above file resolution is a real defect.
        if ($worst -lt 1e-7) {
            Write-Host ("ok   build/emit/SrcChk : 8 waveforms match their closed forms, max error " +
                        $worst.ToString('E2')) -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/SrcChk : max waveform error " + $worst) -ForegroundColor Red
            $script:fail++
        }

        # The stochastic four. Tolerances are STATISTICAL, not numerical: over
        # 20000 samples a sample standard deviation sits within roughly 1% of
        # the true one, so 3% never flakes while still catching a dropped scale
        # factor, a wrong mean, or a broken Box-Muller -- all of which are O(1)
        # errors, not O(1%) ones.
        if ($worst -lt [double]::PositiveInfinity) {
            function Stat($v) {
                $m = 0.0; foreach ($x in $v) { $m += $x }; $m /= $v.Count
                $s = 0.0; foreach ($x in $v) { $s += ($x - $m) * ($x - $m) }
                return @($m, [Math]::Sqrt($s / $v.Count))
            }
            $bad = @()
            $s1 = Stat $wn      # sigma = 2.0, mean = 0.5
            if ([Math]::Abs($s1[0] - 0.5) -gt 0.06) { $bad += "wn mean $($s1[0])" }
            if ([Math]::Abs($s1[1] - 2.0) -gt 0.06) { $bad += "wn sd $($s1[1])" }
            $s2 = Stat $un      # lo = -3, hi = 1 -> mean -1, sd 4/sqrt(12)
            if ([Math]::Abs($s2[0] + 1.0) -gt 0.05) { $bad += "un mean $($s2[0])" }
            if ([Math]::Abs($s2[1] - (4.0 / [Math]::Sqrt(12.0))) -gt 0.05) {
                $bad += "un sd $($s2[1])"
            }
            # Pink noise: sd only. Its MEAN is deliberately not asserted -- 1/f
            # power means most of the energy is at the lowest resolvable
            # frequencies, so the sample mean over any finite window is itself a
            # random walk and does not converge. That is the definition of pink,
            # not a defect, and asserting on it would produce a flaky test.
            $s3 = Stat $pn
            if ([Math]::Abs($s3[1] - 1.0) -gt 0.10) { $bad += "pn sd $($s3[1])" }

            # PRBS: the two properties that make it an identification signal.
            # Order 9, so one period is 2^9 - 1 = 511 samples, and it must repeat
            # EXACTLY -- a wrong tap set still produces a plausible-looking
            # bitstream, just with a shorter period, which this catches and no
            # statistical check would.
            $lv = ($pr | Sort-Object -Unique)
            if ($lv.Count -ne 2 -or $lv[0] -ne -1.0 -or $lv[1] -ne 1.0) {
                $bad += "pr levels $($lv -join '/')"
            }
            $per = 511
            for ($i = 0; $i -lt ($pr.Count - $per); $i++) {
                if ($pr[$i] -ne $pr[$i + $per]) { $bad += "pr period broken at $i"; break }
            }
            if ($bad.Count -eq 0) {
                Write-Host ("ok   build/emit/SrcChk : noise statistics and PRBS period " +
                            "match their specifications") -ForegroundColor Green
                $script:pass++
            } else {
                Write-Host ("FAIL build/emit/SrcChk : " + ($bad -join '; ')) -ForegroundColor Red
                $script:fail++
            }
        }
    }

    # tests/emit/host.cpp is a hand-written host: it includes the generated
    # HEADER, drives the root boundary that the batch driver cannot, and checks
    # the block offset tables. It fails to link if the
    # generator ever goes back to emitting its own main().
    if ($emitDirs.ContainsKey('drivetrain')) {
        $hostDir = $emitDirs['drivetrain']
        Copy-Item (Join-Path $root 'tests\emit\host.cpp') $hostDir -Force
        Push-Location $hostDir
        $out = (& cl /nologo /std:c++20 /EHsc /W4 /permissive- /utf-8 /O2 /MD `
                    /D_CRT_SECURE_NO_WARNINGS /Fe:host.exe host.cpp 2>&1 | Out-String)
        $built = ($LASTEXITCODE -eq 0 -and $out -notmatch 'warning')
        $ran = $false
        if ($built) {
            & '.\host.exe' 2>&1 | Out-Null
            $ran = ($LASTEXITCODE -eq 0)
        }
        Pop-Location
        if ($built -and $ran) {
            Write-Host "ok   tests/emit/host.cpp : embeds the header and drives the boundary" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL tests/emit/host.cpp" -ForegroundColor Red
            if (-not $built) { Write-Host $out }
            $script:fail++
        }
    }

    # tests/emit/settings_host.cpp is the settings loader (SPEC 14.1) against
    # the same model: conversion, every kind of refusal, all-or-nothing, a
    # refusal that stands, layering with settings(), and the dump round trip.
    if ($emitDirs.ContainsKey('drivetrain')) {
        $hostDir = $emitDirs['drivetrain']
        Copy-Item (Join-Path $root 'tests\emit\settings_host.cpp') $hostDir -Force
        Push-Location $hostDir
        $out = (& cl /nologo /std:c++20 /EHsc /W4 /permissive- /utf-8 /O2 /MD `
                    /D_CRT_SECURE_NO_WARNINGS /Fe:settings_host.exe settings_host.cpp 2>&1 | Out-String)
        $built = ($LASTEXITCODE -eq 0 -and $out -notmatch 'warning')
        $said = ''
        $ran = $false
        if ($built) {
            $said = (& '.\settings_host.exe' 2>&1 | Out-String)
            $ran = ($LASTEXITCODE -eq 0)
        }
        Pop-Location
        if ($built -and $ran) {
            Write-Host "ok   tests/emit/settings_host.cpp : the run-time settings loader" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL tests/emit/settings_host.cpp" -ForegroundColor Red
            if (-not $built) { Write-Host $out } else { Write-Host $said }
            $script:fail++
        }
    }

    # tests/emit/record_host.cpp is the run's own configuration (SPEC 13.3,
    # 13.5, 13.7, 14.1) against the same model: the channel table, the channel
    # calls, layered sections, the dump and the menu read back, and two copies
    # of one model writing their own tables and logs.
    if ($emitDirs.ContainsKey('drivetrain')) {
        $hostDir = $emitDirs['drivetrain']
        Copy-Item (Join-Path $root 'tests\emit\record_host.cpp') $hostDir -Force
        Push-Location $hostDir
        $out = (& cl /nologo /std:c++20 /EHsc /W4 /permissive- /utf-8 /O2 /MD `
                    /D_CRT_SECURE_NO_WARNINGS /Fe:record_host.exe record_host.cpp 2>&1 | Out-String)
        $built = ($LASTEXITCODE -eq 0 -and $out -notmatch 'warning')
        $said = ''
        $ran = $false
        if ($built) {
            $said = (& '.\record_host.exe' 2>&1 | Out-String)
            $ran = ($LASTEXITCODE -eq 0)
        }
        Pop-Location
        if ($built -and $ran) {
            Write-Host "ok   tests/emit/record_host.cpp : recording and logging chosen at run time" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL tests/emit/record_host.cpp" -ForegroundColor Red
            if (-not $built) { Write-Host $out } else { Write-Host $said }
            $script:fail++
        }
    }

    # SPEC 13.8 -- root inputs from a CSV table. tests/emit/inputs_host.cpp
    # writes its tables and checks every rule against InDrive, which has a
    # root input of every kind, each echoed to an output: interpolation and
    # holds, steps, units, the file's end, the refusals, and where a relative
    # name is found.
    if ($emitDirs.ContainsKey('InDrive')) {
        $inDir = $emitDirs['InDrive']
        Copy-Item (Join-Path $root 'tests\emit\inputs_host.cpp') $inDir -Force
        Push-Location $inDir
        $out = (& cl /nologo /std:c++20 /EHsc /W4 /permissive- /utf-8 /O2 /MD `
                    /D_CRT_SECURE_NO_WARNINGS /Fe:inputs_host.exe inputs_host.cpp 2>&1 | Out-String)
        $built = ($LASTEXITCODE -eq 0 -and $out -notmatch 'warning')
        $said = ''
        $ran = $false
        if ($built) {
            $said = (& '.\inputs_host.exe' 2>&1 | Out-String)
            $ran = ($LASTEXITCODE -eq 0)
        }
        Pop-Location
        if ($built -and $ran) {
            Write-Host "ok   tests/emit/inputs_host.cpp : root inputs driven from a CSV table" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL tests/emit/inputs_host.cpp" -ForegroundColor Red
            if (-not $built) { Write-Host $out } else { Write-Host $said }
            $script:fail++
        }
    }

    # SPEC 13.8 -- `hold` written in the sim. Every column of the table changes
    # over its one 40 ms gap: u and w.speed hold until the next row, n is an int
    # and holds anyway, and w.heading, which no line names, ramps.
    if ($emitDirs.ContainsKey('HoldIn')) {
        Push-Location $emitDirs['HoldIn']
        [IO.File]::WriteAllText((Join-Path (Get-Location) 'hold.csv'),
            "time (s),u [m/s],n,w.speed [m/s],w.heading [rad]`n0,1,1,10,0`n0.04,5,2,20,4`n0.05,5,2,20,4`n")
        if (Test-Path 'holdout.csv') { Remove-Item 'holdout.csv' }
        $said = (& '.\build\release\bin\HoldIn.exe' 2>&1 | Out-String)
        $code = $LASTEXITCODE
        $got  = if (Test-Path 'holdout.csv') { @(Get-Content 'holdout.csv' | Select-Object -Skip 1) -join ' ' } else { '' }
        Pop-Location
        $want = '0,1,1,10,0 0.01,1,1,10,1 0.02,1,1,10,2 0.03,1,1,10,3 0.04,5,2,20,4 0.05,5,2,20,4'
        if ($code -eq 0 -and $got -eq $want) {
            Write-Host "ok   build/emit/HoldIn : held inputs step on their rows, the other one ramps" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL build/emit/HoldIn : exit $code, rows [$got], not [$want]" -ForegroundColor Red
            Write-Host $said
            $script:fail++
        }
    }

    # SPEC 5.1b -- strings. tests/emit/text_host.cpp runs Text, which has a
    # string in every place one can go: a setting that flows down two levels
    # and round-trips through the dump, a literal on a wire, a var, the root's
    # input and outputs, a cut logged once, RFC 4180 cells in the recording, a
    # live read, and an inputs file with quoted string cells that replays.
    if ($emitDirs.ContainsKey('Text')) {
        $txDir = $emitDirs['Text']
        Copy-Item (Join-Path $root 'tests\emit\text_host.cpp') $txDir -Force
        Push-Location $txDir
        $out = (& cl /nologo /std:c++20 /EHsc /W4 /permissive- /utf-8 /O2 /MD `
                    /D_CRT_SECURE_NO_WARNINGS /Fe:text_host.exe text_host.cpp 2>&1 | Out-String)
        $built = ($LASTEXITCODE -eq 0 -and $out -notmatch 'warning')
        $said = ''
        $ran = $false
        if ($built) {
            $said = (& '.\text_host.exe' 2>&1 | Out-String)
            $ran = ($LASTEXITCODE -eq 0)
        }
        Pop-Location
        if ($built -and $ran) {
            Write-Host "ok   tests/emit/text_host.cpp : strings in settings, on wires, in vars and on the root" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL tests/emit/text_host.cpp" -ForegroundColor Red
            if (-not $built) { Write-Host $out } else { Write-Host $said }
            $script:fail++
        }

        # SPEC 14.2 -- the same strings through the C interface: Text built as
        # a DLL, found by name from C (tests/emit/c_text.c) and from Python
        # (tests/emit/c_text.py).
        Push-Location $txDir
        $out = (& powershell -NoProfile -File '.\build.ps1' dynamic 2>&1 | Out-String)
        $dll = Join-Path $txDir 'build\release\bin\Text.dll'
        $made = ($LASTEXITCODE -eq 0 -and (Test-Path $dll) -and $out -notmatch 'warning')
        Copy-Item (Join-Path $root 'tests\emit\c_text.c') $txDir -Force
        $cout = (& cl /nologo /TC /W4 /O2 /MD /D_CRT_SECURE_NO_WARNINGS /Fe:c_text.exe c_text.c 2>&1 |
                 Out-String)
        $built = ($LASTEXITCODE -eq 0 -and $cout -notmatch 'warning')
        $said = ''
        $ran = $false
        if ($made -and $built) {
            $said = (& '.\c_text.exe' $dll 2>&1 | Out-String)
            $ran = ($LASTEXITCODE -eq 0)
        }
        Pop-Location
        if ($made -and $built -and $ran) {
            Write-Host "ok   tests/emit/c_text.c : string settings, ports and channels from C" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL tests/emit/c_text.c (made=$made built=$built ran=$ran)" -ForegroundColor Red
            if (-not $made) { Write-Host $out }
            if (-not $built) { Write-Host $cout } else { Write-Host $said }
            $script:fail++
        }
        $python = Get-Command python -ErrorAction SilentlyContinue
        if (-not $python) {
            Write-Host "skip tests/emit/c_text.py : no python on PATH" -ForegroundColor DarkGray
        } elseif ($made) {
            $said = (& $python.Source -I (Join-Path $root 'tests\emit\c_text.py') $dll 2>&1 | Out-String)
            if ($LASTEXITCODE -eq 0) {
                Write-Host "ok   tests/emit/c_text.py : strings from Python, through ctypes" -ForegroundColor Green
                $script:pass++
            } else {
                Write-Host "FAIL tests/emit/c_text.py" -ForegroundColor Red
                Write-Host $said
                $script:fail++
            }
        }
    }

    # se.net over loopback. tests/emit/udp_host.cpp runs UdpLoop: a UdpSender
    # streaming to a UdpReceiver, and a UdpClient talking to a UdpServer that
    # echoes back to whoever wrote. It checks what crossed, who the server's
    # peer is, the faults that stop a run at init(), that enabled = 0 switches
    # a node off, and that an empty payload sends nothing. Ports 47002 to 47005
    # on 127.0.0.1.
    if ($emitDirs.ContainsKey('UdpLoop')) {
        $udpDir = $emitDirs['UdpLoop']
        Copy-Item (Join-Path $root 'tests\emit\udp_host.cpp') $udpDir -Force
        Push-Location $udpDir
        $out = (& cl /nologo /std:c++20 /EHsc /W4 /permissive- /utf-8 /O2 /MD `
                    /D_CRT_SECURE_NO_WARNINGS /Fe:udp_host.exe udp_host.cpp ws2_32.lib 2>&1 | Out-String)
        $built = ($LASTEXITCODE -eq 0 -and $out -notmatch 'warning')
        $said = ''
        $ran = $false
        if ($built) {
            $said = (& '.\udp_host.exe' 2>&1 | Out-String)
            $ran = ($LASTEXITCODE -eq 0)
        }
        Pop-Location
        if ($built -and $ran) {
            Write-Host "ok   tests/emit/udp_host.cpp : UdpSender, UdpReceiver, UdpClient and UdpServer over loopback" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL tests/emit/udp_host.cpp" -ForegroundColor Red
            if (-not $built) { Write-Host $out } else { Write-Host $said }
            $script:fail++
        }
    }

    # se.net's TCP nodes over loopback. tests/emit/tcp_host.cpp runs TcpLoop:
    # a TcpClient and an echoing TcpServer in the model, and a server and two
    # clients whose peers the host plays. It checks that the streams arrive
    # whole, the gap rule, serving clients in turn, a final close, a dropped
    # payload, and the four faults that stop a run at init(). Ports 47011 to
    # 47014 on 127.0.0.1.
    if ($emitDirs.ContainsKey('TcpLoop')) {
        $tcpDir = $emitDirs['TcpLoop']
        Copy-Item (Join-Path $root 'tests\emit\tcp_host.cpp') $tcpDir -Force
        Push-Location $tcpDir
        $out = (& cl /nologo /std:c++20 /EHsc /W4 /permissive- /utf-8 /O2 /MD `
                    /D_CRT_SECURE_NO_WARNINGS /Fe:tcp_host.exe tcp_host.cpp ws2_32.lib 2>&1 | Out-String)
        $built = ($LASTEXITCODE -eq 0 -and $out -notmatch 'warning')
        $said = ''
        $ran = $false
        if ($built) {
            $said = (& '.\tcp_host.exe' 2>&1 | Out-String)
            $ran = ($LASTEXITCODE -eq 0)
        }
        Pop-Location
        if ($built -and $ran) {
            Write-Host "ok   tests/emit/tcp_host.cpp : TcpClient and TcpServer over loopback" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL tests/emit/tcp_host.cpp" -ForegroundColor Red
            if (-not $built) { Write-Host $out } else { Write-Host $said }
            $script:fail++
        }
    }

    # SPEC 13.8 -- a recorded run replays. The drivetrain exe is driven by a
    # hand-written table (a ramp, a step, a km/h column), recording its own
    # inputs at every tick; then that recording drives a second run. The
    # inputs must come back as recorded, the model columns must agree to the
    # recorder's 9 digits, the table must end the run at 3 s where
    # sim.duration says 5, and the zero-input warning must be gone.
    if ($emitDirs.ContainsKey('drivetrain')) {
        $dtDir = $emitDirs['drivetrain']
        [IO.File]::WriteAllText((Join-Path $dtDir 'ramp.csv'),
            "time (s),axle_torque [N*m],ground_speed [km/h]`n0,0,0`n1,200,18`n1,300,18`n3,300,36`n")
        foreach ($n in 1, 2) {
            [IO.File]::WriteAllText((Join-Path $dtDir "replay$n.se-sim"),
                ("sim Replay {`nrecord {`n    clear;`n    file  = `"replay$n.csv`";`n    every = 1;`n" +
                 "    axle_torque;`n    ground_speed;`n    whl.state.omega;`n    tc.out.torque_cut;`n}`n}`n"))
        }
        Push-Location $dtDir
        $said1 = (& '.\build\release\bin\Drivetrain.exe' --inputs ramp.csv --settings replay1.se-sim 2>&1 | Out-String)
        $code1 = $LASTEXITCODE
        $said2 = (& '.\build\release\bin\Drivetrain.exe' --settings replay2.se-sim --inputs replay1.csv 2>&1 | Out-String)
        $code2 = $LASTEXITCODE
        $a = @(); $b = @()
        if (Test-Path 'replay1.csv') { $a = @(Get-Content 'replay1.csv') }
        if (Test-Path 'replay2.csv') { $b = @(Get-Content 'replay2.csv') }
        Pop-Location
        $why = @()
        if ($code1 -ne 0 -or $code2 -ne 0) { $why += "exit codes $code1, $code2" }
        if (($said1 + $said2) -match 'nothing drives the root inputs') { $why += 'the zero-input warning is still printed' }
        if ($a.Count -ne 3002 -or $b.Count -ne 3002) { $why += ("rows " + $a.Count + " and " + $b.Count + ", want 3002 (a header, 0 to 3 s)") }
        if ($why.Count -eq 0) {
            if (-not $a[3001].StartsWith('3,')) { $why += ("the last row is " + $a[3001]) }
            if (-not $a[1001].StartsWith('1,300,5,')) { $why += ("at 1 s, the step and 18 km/h as 5 m/s: " + $a[1001]) }
            $worst = 0.0
            for ($i = 1; $i -lt $a.Count -and $why.Count -eq 0; $i++) {
                $x = $a[$i].Split(','); $y = $b[$i].Split(',')
                if (($x[0..2] -join ',') -ne ($y[0..2] -join ',')) { $why += "row ${i}: inputs differ"; break }
                foreach ($c in 3, 4) {
                    # The same text is the same value, and that covers an
                    # `inf`, which the model's torque cut reaches on the
                    # first tick and [double] does not read.
                    if ($x[$c] -eq $y[$c]) { continue }
                    $p = 0.0; $q = 0.0
                    $inv = [Globalization.CultureInfo]::InvariantCulture
                    $any = [Globalization.NumberStyles]::Float
                    if (-not ([double]::TryParse($x[$c], $any, $inv, [ref]$p) -and
                              [double]::TryParse($y[$c], $any, $inv, [ref]$q))) {
                        $why += ("row ${i}: " + $x[$c] + " replays as " + $y[$c]); break
                    }
                    $e = [Math]::Abs($p - $q) / (1.0 + [Math]::Abs($p))
                    if ($e -gt $worst) { $worst = $e }
                }
            }
            if ($worst -gt 1e-6) { $why += ("model columns differ by " + $worst.ToString('E2')) }
        }
        if ($why.Count -eq 0) {
            Write-Host ("ok   build/emit/drivetrain --inputs : a recorded run replays, model columns within " +
                        $worst.ToString('E2')) -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/drivetrain --inputs : " + ($why -join '; ')) -ForegroundColor Red
            Write-Host $said1
            Write-Host $said2
            $script:fail++
        }
    }

    # examples/user_input reads whatever devices this machine has, so its run
    # is held to what is true of any of them. Joystick 15 is one nobody has: a
    # missing device reads as zeros, says so on `connected`, and does not end
    # the run. A key name that is not a key does end it, at init(). The mouse
    # columns are wherever the pointer is, and are not looked at.
    # tests/linux.sh runs the same two through evdev.
    if ($emitDirs.ContainsKey('userinput')) {
        $uiDir = $emitDirs['userinput']
        [IO.File]::WriteAllText((Join-Path $uiDir 'nostick.se-sim'),
            ("sim NoStick {`nsim.duration = 2 (s);`ndriver.source = JOYSTICK;`ndriver.joystick.device = 15;`n" +
             "record { file = `"nostick.csv`"; }`n}`n"))
        [IO.File]::WriteAllText((Join-Path $uiDir 'badkey.se-sim'),
            "sim BadKey { driver.steer_keys.neg = `"NOPE`"; }`n")
        Push-Location $uiDir
        Remove-Item 'nostick.csv' -ErrorAction SilentlyContinue
        $said1 = (& '.\build\release\bin\Drive.exe' --settings nostick.se-sim 2>&1 | Out-String)
        $code1 = $LASTEXITCODE
        $said2 = (& '.\build\release\bin\Drive.exe' --settings badkey.se-sim 2>&1 | Out-String)
        $code2 = $LASTEXITCODE
        $rows = @()
        if (Test-Path 'nostick.csv') { $rows = @(Import-Csv 'nostick.csv') }
        Pop-Location
        $why = @()
        if ($code1 -ne 0) { $why += "exit code $code1 with no joystick" }
        if ($rows.Count -ne 41) { $why += ("rows " + $rows.Count + ", want 41 (0 to 2 s)") }
        $want = @{ 'driver.joystick.connected [-]' = '0'; 'driver.select.active [user_input.Source]' = '1'
                   'driver.select.x [-]' = '0'; 'driver.select.y [-]' = '0'
                   'cart.speed [m/s]' = '0'; 'cart.heading [rad]' = '0' }
        foreach ($c in $want.Keys) {
            $off = @($rows | Where-Object { $_.$c -ne $want[$c] })
            if ($off.Count -gt 0) { $why += ("$c is '" + $off[0].$c + "', want " + $want[$c]) }
        }
        if ($code2 -ne 1 -or -not $said2.Contains("there is no key named 'NOPE'")) {
            $why += "a bad key name: exit code $code2"
        }
        if ($why.Count -eq 0) {
            Write-Host "ok   build/emit/userinput : a missing joystick reads as zeros and the run completes; a bad key name ends it" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL build/emit/userinput : " + ($why -join '; ')) -ForegroundColor Red
            Write-Host $said1
            Write-Host $said2
            $script:fail++
        }
    }

    # tests/emit/two_models.cpp includes two public headers in one TU and
    # links both implementations, each of which includes the engine runtime.
    if ($emitDirs.ContainsKey('drivetrain') -and $emitDirs.ContainsKey('Decay')) {
        $twoDir = Join-Path $root 'build\emit\two-models'
        if (Test-Path $twoDir) { Remove-Item -Recurse -Force $twoDir }
        New-Item -ItemType Directory -Force $twoDir | Out-Null
        Copy-Item (Join-Path $root 'tests\emit\two_models.cpp') $twoDir -Force
        $dtDir = $emitDirs['drivetrain']
        $dcDir = $emitDirs['Decay']
        Push-Location $twoDir
        $out = (& cl /nologo /std:c++20 /EHsc /W4 /permissive- /utf-8 /O2 /MD `
                    /D_CRT_SECURE_NO_WARNINGS "/I$dtDir" "/I$dcDir" /Fe:two_models.exe `
                    two_models.cpp (Join-Path $dtDir 'Drivetrain.cpp') `
                    (Join-Path $dcDir 'Decay.cpp') 2>&1 | Out-String)
        $built = ($LASTEXITCODE -eq 0 -and $out -notmatch 'warning')
        $ran = $false
        if ($built) {
            & '.\two_models.exe' 2>&1 | Out-Null
            $ran = ($LASTEXITCODE -eq 0)
        }
        Pop-Location
        if ($built -and $ran) {
            Write-Host "ok   tests/emit/two_models.cpp : two public headers in one TU, two implementations in one program" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL tests/emit/two_models.cpp" -ForegroundColor Red
            if (-not $built) { Write-Host $out }
            $script:fail++
        }
    }

    # SPEC 14.2 -- the C interface. `build.ps1 dynamic` gives a DLL that exports
    # se_sim.h's functions and nothing else. tests/emit/c_host.c is compiled as
    # C and finds every function by name, as a foreign language would; its run
    # writes c_host.csv, which must be the C++ exe's table of the same run,
    # byte for byte. tests/emit/c_host.py does the essentials through ctypes.
    if ($emitDirs.ContainsKey('drivetrain')) {
        $hostDir = $emitDirs['drivetrain']
        Push-Location $hostDir
        $out = (& powershell -NoProfile -File '.\build.ps1' dynamic 2>&1 | Out-String)
        $dll = Join-Path $hostDir 'build\release\bin\Drivetrain.dll'
        $made = ($LASTEXITCODE -eq 0 -and (Test-Path $dll) -and $out -notmatch 'warning' -and
                 (Test-Path 'build\release\lib\Drivetrain_dll.lib') -and
                 (Test-Path 'build\release\include\se_sim.h'))
        # Only se_ names leave the DLL: as many exports as se_sim.h declares.
        $declared = @(Select-String -Path 'se_sim.h' -Pattern '^SE_API ').Count
        $exports = @((& dumpbin /nologo /exports $dll) | Where-Object { $_ -match '^\s+\d+\s+[0-9A-F]+\s+[0-9A-F]+\s+(\S+)' } |
                     ForEach-Object { $matches[1] })
        $onlySe = $made -and $exports.Count -eq $declared -and $declared -gt 60 -and
                  -not ($exports | Where-Object { $_ -notmatch '^se_' })
        Copy-Item (Join-Path $root 'tests\emit\c_host.c') $hostDir -Force
        $cout = (& cl /nologo /TC /W4 /O2 /MD /D_CRT_SECURE_NO_WARNINGS /Fe:c_host.exe c_host.c 2>&1 |
                 Out-String)
        $built = ($LASTEXITCODE -eq 0 -and $cout -notmatch 'warning')
        $said = ''
        $ran = $false
        if ($made -and $built) {
            Remove-Item 'c_host.csv' -ErrorAction SilentlyContinue
            $said = (& '.\c_host.exe' $dll 2>&1 | Out-String)
            $ran = ($LASTEXITCODE -eq 0)
        }
        # The same run from the C++ exe: the sim's channels, inputs at zero.
        [IO.File]::WriteAllText((Join-Path (Get-Location) 'c_ref.se-sim'),
            "sim CRef { record { file = `"c_ref.csv`"; } }`n")
        & '.\build\release\bin\Drivetrain.exe' --settings c_ref.se-sim 2>&1 | Out-Null
        $same = $ran -and (Test-Path 'c_ref.csv') -and (Test-Path 'c_host.csv') -and
                ((Get-FileHash 'c_ref.csv').Hash -eq (Get-FileHash 'c_host.csv').Hash)
        Pop-Location
        if ($onlySe -and $built -and $ran -and $same) {
            Write-Host ("ok   tests/emit/c_host.c : the DLL exports " + $exports.Count +
                        " se_ functions, found by name from C; the run's table is the exe's") -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host ("FAIL tests/emit/c_host.c (made=$made exports=" + $exports.Count +
                        "/$declared built=$built ran=$ran same=$same)") -ForegroundColor Red
            if (-not $made) { Write-Host $out }
            if (-not $built) { Write-Host $cout } else { Write-Host $said }
            $script:fail++
        }

        $python = Get-Command python -ErrorAction SilentlyContinue
        if (-not $python) {
            Write-Host "skip tests/emit/c_host.py : no python on PATH" -ForegroundColor DarkGray
        } elseif ($made) {
            $said = (& $python.Source -I (Join-Path $root 'tests\emit\c_host.py') $dll 2>&1 | Out-String)
            if ($LASTEXITCODE -eq 0) {
                Write-Host "ok   tests/emit/c_host.py : the DLL from Python, through ctypes" -ForegroundColor Green
                $script:pass++
            } else {
                Write-Host "FAIL tests/emit/c_host.py" -ForegroundColor Red
                Write-Host $said
                $script:fail++
            }
        }
    }

    # SPEC 14.2 -- every model exports the same names, so two share a program
    # only under SE_C_PREFIX. Each model's static library is built with its own
    # prefix, and one C program links both. se_sim.h must be the same text in
    # both emit directories: the header is the model-independent half.
    if ($emitDirs.ContainsKey('drivetrain') -and $emitDirs.ContainsKey('Decay')) {
        $dtDir = $emitDirs['drivetrain']
        $dcDir = $emitDirs['Decay']
        $libs = $true
        foreach ($p in @(@{ dir = $dtDir; prefix = 'dt_' }, @{ dir = $dcDir; prefix = 'dc_' })) {
            Push-Location $p.dir
            $o = (& powershell -NoProfile -File '.\build.ps1' lib -CPrefix $p.prefix 2>&1 | Out-String)
            if ($LASTEXITCODE -ne 0 -or $o -match 'warning') { $libs = $false; Write-Host $o }
            Pop-Location
        }
        $sameHeader = (Get-FileHash (Join-Path $dtDir 'se_sim.h')).Hash -eq
                      (Get-FileHash (Join-Path $dcDir 'se_sim.h')).Hash
        $stDir = Join-Path $root 'build\emit\c-static'
        if (Test-Path $stDir) { Remove-Item -Recurse -Force $stDir }
        New-Item -ItemType Directory -Force $stDir | Out-Null
        foreach ($f in @('c_static.c', 'c_static_dt.c', 'c_static_dc.c')) {
            Copy-Item (Join-Path $root "tests\emit\$f") $stDir -Force
        }
        Push-Location $stDir
        $out = (& cl /nologo /W4 /O2 /MD /D_CRT_SECURE_NO_WARNINGS "/I$dtDir" /Fe:c_static.exe `
                    c_static.c c_static_dt.c c_static_dc.c `
                    (Join-Path $dtDir 'build\release\lib\Drivetrain.lib') `
                    (Join-Path $dcDir 'build\release\lib\Decay.lib') 2>&1 | Out-String)
        $built = ($libs -and $LASTEXITCODE -eq 0 -and $out -notmatch 'warning')
        $said = ''
        $ran = $false
        if ($built) {
            $said = (& '.\c_static.exe' 2>&1 | Out-String)
            $ran = ($LASTEXITCODE -eq 0)
        }
        Pop-Location
        if ($sameHeader -and $built -and $ran) {
            Write-Host "ok   tests/emit/c_static.c : two models' C interfaces in one program, by prefix" -ForegroundColor Green
            $script:pass++
        } else {
            Write-Host "FAIL tests/emit/c_static.c (sameHeader=$sameHeader built=$built ran=$ran)" -ForegroundColor Red
            if (-not $built) { Write-Host $out } else { Write-Host $said }
            $script:fail++
        }
    }
}


# -----------------------------------------------------------------------------
#  Linux: the generated C++ again, with g++ and clang++, through WSL.
# -----------------------------------------------------------------------------
#  MSVC-clean is not g++-clean: d59e477 fixed warnings no Windows run could
#  show. tests/linux.sh compiles sec, every model emitted above and the
#  must-fail cases with both compilers, and runs what only Linux executes
#  (Decay under ASan and UBSan, UDP through the POSIX sockets branch, the C
#  interface as a .so). It reports one line per check per compiler, which are
#  counted here like any other. Like the MSVC leg it goes looking for its
#  compilers, and says so in one line when they are not there.
if (-not $Update) {
    $ErrorActionPreference = 'Continue'
    $wsl = Get-Command wsl.exe -ErrorAction SilentlyContinue
    $haveLinux = $false
    if ($wsl) {
        & wsl.exe --exec sh -c 'command -v g++ && command -v clang++ && command -v gcc && command -v clang' 2>$null | Out-Null
        $haveLinux = ($LASTEXITCODE -eq 0)
    }
    if (-not $haveLinux) {
        Write-Host "skip Linux leg: no WSL distribution with g++, gcc, clang++ and clang" -ForegroundColor Yellow
    } else {
        # The must-fail cases are emitted by the MSVC leg, which does not run
        # without cl.
        foreach ($cf in $cppFail) {
            $cfOut = Join-Path $emitOut $cf.name
            if (-not (Test-Path (Join-Path $cfOut 'build.sh'))) {
                New-Item -ItemType Directory -Force $cfOut | Out-Null
                & $sec --no-color --no-default-roots --quiet --emit -I 'tests/cppfail/lib' `
                    -o ($cfOut.Replace('\', '/')) ("tests/cppfail/" + $cf.name + ".se-sim")
            }
        }
        # Paths relative to the checkout: the script cds there itself, so
        # nothing has to be translated into a /mnt path on the way across.
        $rel = { param($d) $d.Substring($root.Length + 1).Replace('\', '/') }
        $linuxArgs = @()
        foreach ($cf in $cppFail) {
            $type = 'RunView'
            if ($cf.type) { $type = $cf.type }
            $linuxArgs += '--cppfail'
            $linuxArgs += ((& $rel (Join-Path $emitOut $cf.name)) + ':' + $cf.member + ':' + $cf.legal + ':' + $type)
        }
        foreach ($name in ($syntaxDirs.Keys | Sort-Object)) {
            $linuxArgs += '--syntax'
            $linuxArgs += (& $rel $syntaxDirs[$name])
        }
        foreach ($name in ($emitDirs.Keys | Sort-Object)) { $linuxArgs += (& $rel $emitDirs[$name]) }
        # While wsl.exe runs it holds the console in a mode where a newline
        # does not return to column 0, so each line printed meanwhile would
        # start where the last one ended. A carriage return before the newline
        # puts it back; a redirected run does not need one in its log.
        $eol = ''
        if (-not [Console]::IsOutputRedirected) { $eol = "`r" }
        # --exec: no shell in between, so nothing in an argument is expanded.
        & wsl.exe --cd $root --exec bash tests/linux.sh @linuxArgs 2>&1 | ForEach-Object {
            $line = "$_"
            if ($line.StartsWith('ok   ')) {
                Write-Host ($line + $eol) -ForegroundColor Green
                $script:pass++
            } elseif ($line.StartsWith('FAIL ')) {
                Write-Host ($line + $eol) -ForegroundColor Red
                $script:fail++
            } else {
                Write-Host ($line + $eol)
            }
        }
    }
}

Pop-Location

$OutputEncoding = $priorPipe
if ($null -ne $priorConsole) {
    try { [Console]::OutputEncoding = $priorConsole } catch { }
}

if ($Update) {
    Write-Host ""
    Write-Host "$script:updated expectation files written"
    exit 0
}
Write-Host ""
if ($script:fail -eq 0) {
    Write-Host "$script:pass passed" -ForegroundColor Green
    exit 0
}
Write-Host "$script:pass passed, $script:fail failed" -ForegroundColor Red
exit 1
