# -----------------------------------------------------------------------------
#  The web monitor (SPEC 14.3), driven from outside the way a browser drives it.
#
#  Called by tests/run.ps1 with an emitted, built Decay: it starts the exe in
#  the background with --debug or --monitor, talks to it over HTTP and a
#  WebSocket (System.Net.WebSockets, so no Python and no skip), and prints one
#  `ok   ...` or `FAIL ...` line per check, which run.ps1 counts.
#
#      powershell -NoProfile -File monitor_test.ps1 -Dir build\emit\Decay
#
#  Ports 47110-47113 on loopback. The network-bind case listens on 127.0.0.2,
#  which is not 127.0.0.1 and so gets a token, without asking the firewall.
# -----------------------------------------------------------------------------
param([Parameter(Mandatory = $true)][string]$Dir)

$ErrorActionPreference = 'Continue'
# Absolute from here on: a relative `build\...` run with & reads as module\command,
# and the plain runs below happen from inside $Dir.
if (-not (Test-Path -LiteralPath $Dir -PathType Container)) {
    Write-Output "FAIL build/emit/Decay : no such directory: $Dir"
    exit 1
}
$Dir = (Resolve-Path -LiteralPath $Dir).ProviderPath
$exe = Join-Path $Dir 'build\release\bin\Decay.exe'
$tag = 'build/emit/Decay'

function Report([bool]$good, [string]$what, [string]$detail = '') {
    if ($good) { Write-Output "ok   $tag : $what" }
    else { Write-Output ("FAIL $tag : $what" + $(if ($detail) { " ($detail)" } else { '' })) }
}

function Start-Exe([string]$argText, [string]$name) {
    $err = Join-Path $Dir "$name.stderr.txt"
    $p = Start-Process -FilePath $exe -ArgumentList $argText -WorkingDirectory $Dir -PassThru `
                       -WindowStyle Hidden -RedirectStandardError $err `
                       -RedirectStandardOutput (Join-Path $Dir "$name.stdout.txt")
    $null = $p.Handle   # without it, ExitCode reads empty once the process is gone
    return @{ proc = $p; err = $err }
}

function Wait-Port([string]$hostName, [int]$port) {
    $until = (Get-Date).AddSeconds(10)
    while ((Get-Date) -lt $until) {
        try {
            $c = New-Object System.Net.Sockets.TcpClient
            $c.Connect($hostName, $port)
            $c.Close()
            return $true
        } catch { Start-Sleep -Milliseconds 100 }
    }
    return $false
}

function Get-Status([string]$url) {
    try {
        $r = Invoke-WebRequest -Uri $url -UseBasicParsing -TimeoutSec 5
        return @{ code = [int]$r.StatusCode; body = $r.Content }
    } catch [System.Net.WebException] {
        if ($_.Exception.Response) { return @{ code = [int]$_.Exception.Response.StatusCode; body = '' } }
        return @{ code = 0; body = '' }
    }
}

function Open-Ws([string]$url, [string]$origin = '') {
    $ws = New-Object System.Net.WebSockets.ClientWebSocket
    if ($origin) { $ws.Options.SetRequestHeader('Origin', $origin) }
    try {
        if (-not $ws.ConnectAsync([Uri]$url, [Threading.CancellationToken]::None).Wait(5000)) { return $null }
    } catch { return $null }
    if ($ws.State -ne 'Open') { return $null }
    $script:inbox = New-Object System.Collections.Generic.List[object]
    return $ws
}

function Send-Ws($ws, [hashtable]$msg) {
    $script:nextId++
    $msg.id = $script:nextId
    $bytes = [Text.Encoding]::UTF8.GetBytes(($msg | ConvertTo-Json -Compress -Depth 5))
    $seg = New-Object System.ArraySegment[byte] -ArgumentList @(, $bytes)
    $null = $ws.SendAsync($seg, 'Text', $true, [Threading.CancellationToken]::None).Wait(5000)
    return $script:nextId
}

# The next message, parsed; $null if none arrives in time or the socket closed.
function Read-Ws($ws, [int]$ms) {
    $buf = New-Object byte[] 65536
    $text = New-Object System.Text.StringBuilder
    $deadline = (Get-Date).AddMilliseconds($ms)
    if ($null -eq $script:pending) { $script:pending = @{} }
    do {
        $task = $script:pending[$ws]
        if ($null -eq $task) {
            $seg = New-Object System.ArraySegment[byte] -ArgumentList @(, $buf)
            $script:segbuf = $buf
            $task = $ws.ReceiveAsync($seg, [Threading.CancellationToken]::None)
            $script:pending[$ws] = $task
        }
        $left = [int][Math]::Max(1, ($deadline - (Get-Date)).TotalMilliseconds)
        try { $done = $task.Wait($left) } catch { $script:pending[$ws] = $null; return $null }
        if (-not $done) { return $null }
        $script:pending[$ws] = $null
        $r = $task.Result
        if ($r.MessageType -eq 'Close') { return $null }
        $null = $text.Append([Text.Encoding]::UTF8.GetString($script:segbuf, 0, $r.Count))
    } while (-not $r.EndOfMessage)
    return ($text.ToString() | ConvertFrom-Json)
}

# Read until a message satisfies the test; every message read goes to $seen.
function Wait-Msg($ws, [scriptblock]$test, [int]$ms = 5000) {
    $deadline = (Get-Date).AddMilliseconds($ms)
    while ((Get-Date) -lt $deadline) {
        $left = [int][Math]::Max(1, ($deadline - (Get-Date)).TotalMilliseconds)
        $m = Read-Ws $ws $left
        if ($null -eq $m) { return $null }
        $script:seen.Add($m)
        if (& $test $m) { return $m }
    }
    return $null
}

function Close-Ws($ws) {
    if ($ws -and $ws.State -eq 'Open') {
        try { $null = $ws.CloseAsync('NormalClosure', 'bye', [Threading.CancellationToken]::None).Wait(2000) } catch {}
    }
}

$script:nextId = 0
$script:seen = New-Object System.Collections.Generic.List[object]
$procs = @()

try {
    # A plain run of each length first: the CSVs the served runs must equal.
    Push-Location $Dir
    & $exe 2>&1 | Out-Null
    Copy-Item 'decay.csv' 'decay.plain.csv' -Force
    & $exe --set "sim.duration = 1.5 (s)" 2>&1 | Out-Null
    Copy-Item 'decay.csv' 'decay.plain15.csv' -Force
    Pop-Location

    # ── --debug: a browser drives ────────────────────────────────────────────
    $d = Start-Exe '--debug 47110' 'debug'
    $procs += $d.proc
    $up = Wait-Port '127.0.0.1' 47110
    Report $up '--debug listens on its port'
    $page = Get-Status 'http://127.0.0.1:47110/'
    Report ($page.code -eq 200 -and $page.body -match 'sim monitor') 'GET / serves the page' "status $($page.code)"
    $ws = Open-Ws 'ws://127.0.0.1:47110/ws'
    Report ($null -ne $ws) 'the WebSocket opens'
    $hello = Wait-Msg $ws { param($m) $m.type -eq 'hello' }
    Report ($hello -and $hello.model -eq 'Decay' -and $hello.mode -eq 'debug' -and
            ($hello.channels | Where-Object { $_.p -eq 'out.value' })) 'hello names the model, the mode and the channels'
    $step = [double]$hello.step
    $st = Wait-Msg $ws { param($m) $m.type -eq 'state' }
    Report ($st -and $st.state -eq 'configured') '--debug waits for Start' "$($st.state)"

    $null = Send-Ws $ws @{ cmd = 'subscribe'; patterns = @('out.*'); hz = 20 }
    $r = Wait-Msg $ws { param($m) $m.type -eq 'reply' -and $m.cmd -eq 'subscribe' }
    Report ($r -and $r.ok) 'a pattern subscribes'

    $null = Send-Ws $ws @{ cmd = 'start'; paused = $true }
    $st = Wait-Msg $ws { param($m) $m.type -eq 'state' -and $m.state -eq 'paused' }
    Report ($st -and [int64]$st.tick -eq 0) 'Start paused stops before the first tick' "tick $($st.tick)"

    $null = Send-Ws $ws @{ cmd = 'step'; n = 10 }
    $st = Wait-Msg $ws { param($m) $m.type -eq 'state' -and $m.state -eq 'paused' }
    Report ($st -and [int64]$st.tick -eq 10) 'step 10 runs ten ticks' "tick $($st.tick)"

    $null = Send-Ws $ws @{ cmd = 'run_to'; t = 0.1 }
    $st = Wait-Msg $ws { param($m) $m.type -eq 'state' -and $m.state -eq 'paused' }
    $want = [Math]::Round(0.1 / $step)
    Report ($st -and [int64]$st.tick -eq $want) 'run_to 0.1 pauses at the tick that samples 0.1 s' "tick $($st.tick), want $want"
    $u1 = Wait-Msg $ws { param($m) $m.type -eq 'health' } 2000
    Start-Sleep -Milliseconds 700
    $u2 = Wait-Msg $ws { param($m) $m.type -eq 'health' } 2000
    Report ($u1 -and $u2 -and $u1.tick -eq $u2.tick) 'a paused run does not tick'

    $null = Send-Ws $ws @{ cmd = 'arm'; bid = 1; path = 'out.value'; op = '<'; a = 0.5 }
    $r = Wait-Msg $ws { param($m) $m.type -eq 'reply' -and $m.cmd -eq 'arm' }
    Report ($r -and $r.ok) 'a breakpoint arms'
    $null = Send-Ws $ws @{ cmd = 'resume' }
    $b = Wait-Msg $ws { param($m) $m.type -eq 'break' }
    $cross = [Math]::Log(2) / 2
    Report ($b -and [double]$b.t -ge $cross -and [double]$b.t - $step -lt $cross -and [double]$b.value -lt 0.5) `
           'the breakpoint pauses at the first tick past the crossing' "t $($b.t), crossing $cross"
    $st = Wait-Msg $ws { param($m) $m.type -eq 'state' -and $m.state -eq 'paused' }
    Report ($null -ne $st) 'and the run is paused there'

    $script:seen.Clear()
    $null = Send-Ws $ws @{ cmd = 'disarm'; bid = 1 }
    $null = Send-Ws $ws @{ cmd = 'resume' }
    $st = Wait-Msg $ws { param($m) $m.type -eq 'state' -and $m.state -eq 'finished' } 10000
    Report ($st -and [int]$st.code -eq 0) 'resumed, it runs to the end and finishes clean' "$($st.state) $($st.code)"
    $ups = @($script:seen | Where-Object { $_.type -eq 'update' })
    $bandOk = $ups.Count -gt 0
    foreach ($u in $ups) {
        foreach ($p in $u.ch.PSObject.Properties) {
            $v = $p.Value
            if (-not ([double]$v[1] -le [double]$v[0] -and [double]$v[0] -le [double]$v[2])) { $bandOk = $false }
        }
    }
    Report $bandOk 'every update has min <= last <= max' "$($ups.Count) updates"

    $null = Send-Ws $ws @{ cmd = 'set'; path = 'k'; value = '3 (1/s)' }
    $r = Wait-Msg $ws { param($m) $m.type -eq 'reply' -and $m.cmd -eq 'set' }
    Report ($r -and -not $r.ok -and $r.error -match 'restart') 'settings are refused once a run has begun'

    $null = Send-Ws $ws @{ cmd = 'restart' }
    $st = Wait-Msg $ws { param($m) $m.type -eq 'state' -and $m.state -eq 'configured' }
    Report ($null -ne $st) 'restart goes back to configured'
    $null = Send-Ws $ws @{ cmd = 'set'; path = 'sim.duration'; value = '1.5 (s)' }
    $r = Wait-Msg $ws { param($m) $m.type -eq 'reply' -and $m.cmd -eq 'set' }
    Report ($r -and $r.ok) 'a setting changes before Start'
    $null = Send-Ws $ws @{ cmd = 'load'; text = 'nonsense = 1;' }
    $r = Wait-Msg $ws { param($m) $m.type -eq 'reply' -and $m.cmd -eq 'load' }
    Report ($r -and -not $r.ok) 'a bad settings source is refused'
    $null = Send-Ws $ws @{ cmd = 'start' }
    $st = Wait-Msg $ws { param($m) $m.type -eq 'state' -and $m.state -eq 'finished' } 10000
    Report ($st -and [int]$st.code -eq 0) 'and the configuration it refused did not stick'
    $same = (Get-FileHash (Join-Path $Dir 'decay.csv')).Hash -eq (Get-FileHash (Join-Path $Dir 'decay.plain15.csv')).Hash
    Report $same 'the restarted run records what a plain run of that length does'

    $null = Send-Ws $ws @{ cmd = 'quit' }
    $exited = $d.proc.WaitForExit(5000)
    Report ($exited -and $d.proc.ExitCode -eq 0) 'quit ends the program' "exit $(if ($exited) { $d.proc.ExitCode } else { 'none' })"
    Close-Ws $ws

    # ── --monitor: the run goes on its own, and is watched ──────────────────
    $m = Start-Exe '--monitor 47111 --realtime 10ms' 'monitor'
    $procs += $m.proc
    $null = Wait-Port '127.0.0.1' 47111
    $ws = Open-Ws 'ws://127.0.0.1:47111/ws'
    $hello = Wait-Msg $ws { param($x) $x.type -eq 'hello' }
    Report ($hello -and $hello.mode -eq 'monitor') '--monitor serves the run as it goes'
    $null = Send-Ws $ws @{ cmd = 'subscribe'; patterns = @('out.value'); hz = 10 }
    $script:seen.Clear()
    $null = Send-Ws $ws @{ cmd = 'start' }
    $r = Wait-Msg $ws { param($x) $x.type -eq 'reply' -and $x.cmd -eq 'start' }
    Report ($r -and -not $r.ok -and $r.error -match 'read-only') 'a command that would change the run is refused'
    $st = Wait-Msg $ws { param($x) $x.type -eq 'state' -and $x.state -eq 'finished' } 10000
    Report ($st -and [int]$st.code -eq 0) 'the browser sees the run finish'
    # Paced, the run's wall time has caught up with its sim time when it ends,
    # and the final state carries the reading taken then, not an older one.
    $wallOk = $st -and [double]$st.wall -ge [double]$st.t - 0.05 -and [double]$st.wall -lt [double]$st.t + 0.5
    Report $wallOk 'the final state carries the wall time as the run finished' "wall $($st.wall) s at t $($st.t) s"
    $ups =@($script:seen | Where-Object { $_.type -eq 'update' -and $_.ch.'out.value' })
    $close = $ups.Count -ge 5
    foreach ($u in $ups) {
        $v = $u.ch.'out.value'
        if ([Math]::Abs([double]$v[0] - [Math]::Exp(-2 * [double]$u.t)) -gt 1e-6) { $close = $false }
        if (-not ([double]$v[1] -le [double]$v[0] -and [double]$v[0] -le [double]$v[2])) { $close = $false }
    }
    Report $close 'updates at about 10 Hz track exp(-2t), each inside its band' "$($ups.Count) updates"
    $exited = $m.proc.WaitForExit(5000)
    Report ($exited -and $m.proc.ExitCode -eq 0) '--monitor exits with the run'
    $same = (Get-FileHash (Join-Path $Dir 'decay.csv')).Hash -eq (Get-FileHash (Join-Path $Dir 'decay.plain.csv')).Hash
    Report $same 'and records exactly what the run records without it'
    Close-Ws $ws

    # ── who may connect ─────────────────────────────────────────────────────
    $a = Start-Exe '--monitor 127.0.0.2:47112 --realtime 10ms --set "sim.duration = 20 (s)"' 'access'
    $procs += $a.proc
    $null = Wait-Port '127.0.0.2' 47112
    Start-Sleep -Milliseconds 200
    $line = (Get-Content $a.err -Raw)
    $tok = if ($line -match '\?t=([0-9a-f]+)') { $Matches[1] } else { '' }
    Report ($tok.Length -eq 32) 'off 127.0.0.1 a token is made up and printed' $line
    Report ((Get-Status 'http://127.0.0.2:47112/').code -eq 403) 'without it the page is refused'
    Report ((Get-Status "http://127.0.0.2:47112/?t=bad$tok").code -eq 403) 'and with a wrong one'
    Report ((Get-Status "http://127.0.0.2:47112/?t=$tok").code -eq 200) 'with it the page is served'
    Report ($null -eq (Open-Ws 'ws://127.0.0.2:47112/ws')) 'the WebSocket refuses a connection without it'
    $ws = Open-Ws "ws://127.0.0.2:47112/ws?t=$tok"
    Report ($ws -and (Wait-Msg $ws { param($x) $x.type -eq 'hello' })) 'and opens with it'
    Close-Ws $ws
    $a.proc.Kill()

    $t = Start-Exe '--debug 47113 --token s3cret' 'token'
    $procs += $t.proc
    $null = Wait-Port '127.0.0.1' 47113
    Report ((Get-Status 'http://127.0.0.1:47113/').code -eq 403) '--token is required on 127.0.0.1 too'
    Report ((Get-Status 'http://127.0.0.1:47113/?t=s3cret').code -eq 200) 'and accepted'
    Report ($null -eq (Open-Ws 'ws://127.0.0.1:47113/ws?t=s3cret' 'http://evil.example')) `
           'a WebSocket opened by a page from elsewhere is refused'
    $ws = Open-Ws 'ws://127.0.0.1:47113/ws?t=s3cret' 'http://127.0.0.1:47113'
    Report ($ws -and (Wait-Msg $ws { param($x) $x.type -eq 'hello' })) 'one opened by its own page is not'
    $null = Send-Ws $ws @{ cmd = 'quit' }
    $null = $t.proc.WaitForExit(5000)
    Close-Ws $ws
} catch {
    Write-Output "FAIL $tag : monitor test stopped: $($_.Exception.Message)"
} finally {
    foreach ($p in $procs) { if ($p -and -not $p.HasExited) { $p.Kill() } }
}
