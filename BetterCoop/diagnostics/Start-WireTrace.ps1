[CmdletBinding()]
param(
    [Parameter(Mandatory)][int]$GamePid,
    [Parameter(Mandatory)][string]$TraceDirectory
)

$ErrorActionPreference = 'Stop'

$game = Get-Process -Id $GamePid
if ($game.ProcessName -ne 'isaac-ng') {
    throw 'The requested process is not Isaac.'
}
$gameRoot = Split-Path -Parent $game.Path
$root = Join-Path $gameRoot 'tools\IsaacNetDiag\net-trace'
$output = (Get-Item -LiteralPath $TraceDirectory).FullName
if ((Split-Path -Parent $output) -ne $root -or
    (Split-Path -Leaf $output) -notmatch "^\d{8}-\d{6}-\d{3}-$GamePid$") {
    throw 'The output must be the NetTrace session of this game process.'
}

$principal = [Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())
$activity = Join-Path $output 'capture-status.txt'
$etl = Join-Path $output 'network.etl'
$pcap = Join-Path $output 'network.pcapng'
$events = Join-Path $output 'markers.tsv'
$tab = [char]9
$system = if ([Environment]::Is64BitOperatingSystem -and -not [Environment]::Is64BitProcess) {
    'Sysnative'
} else {
    'System32'
}
$pktmon = Join-Path $env:SystemRoot "$system\pktmon.exe"
$filterPrefix = 'BetterCoop-{0}-' -f $PID

function Invoke-PacketMonitor {
    $result = & $pktmon @args
    if ($LASTEXITCODE -ne 0) {
        throw ("PktMon {0} returned {1}. {2}" -f $args[0], $LASTEXITCODE, ($result -join ' '))
    }
    $result
}

function Add-Marker([string]$Event, [string]$Detail = '') {
    ([DateTimeOffset]::UtcNow.ToString('o'), $Event, $Detail) -join $tab |
        Add-Content -LiteralPath $events -Encoding UTF8
}

function Get-GameUdpEndpoints {
    @($game) + @(Get-Process -Name steam -ErrorAction SilentlyContinue) | ForEach-Object {
        $process = $_
        Get-NetUDPEndpoint -OwningProcess $process.Id -ErrorAction SilentlyContinue |
            Select-Object @{n='process';e={$process.ProcessName}}, LocalAddress, LocalPort
    }
}

$started = $false
$stopped = $false
$ownedList = $null
$locked = $false
$originalEncoding = [Console]::OutputEncoding
$mutex = [Threading.Mutex]::new($false, 'Global\IsaacWireTrace')
try {
    if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'PktMon requires elevation.'
    }
    try { $locked = $mutex.WaitOne(0) } catch [Threading.AbandonedMutexException] { $locked = $true }
    if (-not $locked) { throw 'An Isaac WireTrace is already running.' }

    # PktMon writes UTF-8 to the native-command pipe even when a hidden
    # Windows PowerShell console starts with an OEM code page (e.g. CP866).
    [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
    $status = ((Invoke-PacketMonitor status) -join ' ').Trim()
    $filterList = ((Invoke-PacketMonitor filter list) -join ' ').Trim()
    $emptyFilterList = '^(There are no packet filters|Фильтры пакетов не указаны|Packet filters:\s+None|Фильтры пакетов:\s+Нет)[.]?$'
    if ($filterList -notmatch $emptyFilterList) {
        throw 'PktMon already has filters or its output language is unsupported.'
    }
    if ($status -notmatch '^(Packet Monitor is not running|Монитор пакетов не запущен)[.]?$') {
        throw 'PktMon is active or its status is unrecognized.'
    }
    'PktMon ready: idle, no filters (UTF-8).' | Add-Content -LiteralPath $activity -Encoding UTF8

    $endpoints = @(Get-GameUdpEndpoints)
    $ports = @($endpoints.LocalPort | Where-Object { $_ -gt 0 } | Sort-Object -Unique)
    if ($ports.Count -eq 0 -or $ports.Count -gt 32) {
        throw ('Cannot make a narrow PktMon filter for the {0} UDP ports found.' -f $ports.Count)
    }
    ('utc', 'event', 'detail') -join $tab | Set-Content -LiteralPath $events -Encoding UTF8
    $addresses = @(Get-NetIPAddress | Select-Object -ExpandProperty IPAddress -Unique | Sort-Object)
    [ordered]@{role='player'; addresses=$addresses; ports=$ports; endpoints=$endpoints} |
        ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $output 'endpoints.json') -Encoding UTF8

    foreach ($port in $ports) {
        $added = Invoke-PacketMonitor filter add "$filterPrefix$port" -t UDP -p "$port"
        $ownedList = (Invoke-PacketMonitor filter list) -join [Environment]::NewLine
        $added | Add-Content -LiteralPath $activity -Encoding UTF8
    }

    $startup = Invoke-PacketMonitor start --capture --comp nics --type all --pkt-size 192 --file-name $etl --file-size 128 --log-mode circular
    $started = $true
    $startup | Add-Content -LiteralPath $activity -Encoding UTF8
    Add-Marker 'capture_start' ($ports -join ',')

    $timer = [Diagnostics.Stopwatch]::StartNew()
    $nextCheck = 0
    $previousNewPorts = ''
    while (-not $game.WaitForExit(1000) -and $timer.Elapsed.TotalHours -lt 3) {
        if ($timer.Elapsed.TotalSeconds -lt $nextCheck) { continue }
        $nextCheck = $timer.Elapsed.TotalSeconds + 5
        $allPorts = @(Get-GameUdpEndpoints | Select-Object -ExpandProperty LocalPort -Unique | Sort-Object)
        $newPorts = ($allPorts | Where-Object { $_ -notin $ports }) -join ','
        if ($newPorts -ne $previousNewPorts) {
            Add-Marker 'ports_uncovered' $newPorts
            $previousNewPorts = $newPorts
        }
    }
} catch {
    $_.Exception.Message | Add-Content -LiteralPath $activity -Encoding UTF8
} finally {
    try {
        if ($started) {
            try {
                $shutdown = Invoke-PacketMonitor stop
                $stopped = $true
                $shutdown | Add-Content -LiteralPath $activity -Encoding UTF8
                Add-Marker 'capture_stopped'
            } catch {
                $_.Exception.Message | Add-Content -LiteralPath $activity -Encoding UTF8
            }
        }
        if ($ownedList -and (-not $started -or $stopped)) {
            try {
                $currentList = (Invoke-PacketMonitor filter list) -join [Environment]::NewLine
                if ($currentList -ceq $ownedList) {
                    Invoke-PacketMonitor filter remove | Add-Content -LiteralPath $activity -Encoding UTF8
                } else {
                    'PktMon filter list changed during capture. Existing filters were preserved.' |
                        Add-Content -LiteralPath $activity -Encoding UTF8
                }
            } catch {
                $_.Exception.Message | Add-Content -LiteralPath $activity -Encoding UTF8
            }
        }
        if ($stopped -and (Test-Path -LiteralPath $etl)) {
            try {
                Invoke-PacketMonitor etl2pcap $etl --out $pcap |
                    Add-Content -LiteralPath $activity -Encoding UTF8
            } catch {
                $_.Exception.Message | Add-Content -LiteralPath $activity -Encoding UTF8
            }
        }
    } finally {
        if ($locked) { $mutex.ReleaseMutex() }
        $mutex.Dispose()
        [Console]::OutputEncoding = $originalEncoding
    }
}
