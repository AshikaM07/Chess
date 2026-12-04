# Starts the Lichess bot (Weeks 16-17). The bot runs only while this script
# runs: Ctrl-C finishes the current game and stops (quit_after_all_games_finish);
# Ctrl-C a second time stops at once.
#
#   powershell -ExecutionPolicy Bypass -File tools\bot.ps1
#
# - Normal priority, not Idle: the load is one game on one thread, and an
#   Idle-priority stall loses rated games on time (the paired time losses in
#   the 10,000-game check, docs/LOG.md 2026-12-05).
# - Reads bot/config.yml (git-ignored; holds the API token). Refuses to start
#   if it's missing, the token is empty, or the engine binary isn't the
#   pinned one (SHA-256 below).
# - Keeps Windows awake while it runs (tools/keep_awake.ps1); warns, but
#   doesn't refuse, if the power preconditions aren't met.
# - lichess-bot lives outside the repo, in its own venv:
#   C:\Users\Ashika Maje\lichess-bot (pinned at a31b965). Game PGNs and logs
#   go to C:\Users\Ashika Maje\chess-data\bot_games and \bot_logs.
$ErrorActionPreference = 'Stop'

$Repo      = Split-Path -Parent $PSScriptRoot
$Config    = Join-Path $Repo 'bot\config.yml'
$Engine    = Join-Path $Repo 'bot\engines\engine-1168e89.exe'
$EngineSha = 'C6060D938365DDC3B1A3835B56FA3FD20B96FDFB22B40A0B17E1F7F39640B435'  # main 1168e89, bench 289,924
$LBot      = 'C:\Users\Ashika Maje\lichess-bot'
$LBotRev   = 'a31b965'
$Python    = Join-Path $LBot 'venv\Scripts\python.exe'
$Data      = 'C:\Users\Ashika Maje\chess-data'

(Get-Process -Id $PID).PriorityClass = 'Normal'

if (-not (Test-Path $Config)) {
    Write-Error "bot/config.yml not found. Copy bot/config.yml.example to bot/config.yml and put the token in it."
}
$tokenLine = Select-String -Path $Config -Pattern '^\s*token:\s*"?([^"#\s]*)"?' | Select-Object -First 1
if (-not $tokenLine -or [string]::IsNullOrWhiteSpace($tokenLine.Matches[0].Groups[1].Value)) {
    Write-Error "bot/config.yml has no token. Paste the bot account's API token into its 'token' line."
}
if (-not (Test-Path $Engine)) { Write-Error "Pinned engine not found: $Engine" }
$sha = (Get-FileHash -Algorithm SHA256 $Engine).Hash
if ($sha -ne $EngineSha) { Write-Error "Engine binary is not the pinned build (SHA-256 $sha, expected $EngineSha)." }
if (-not (Test-Path $Python)) { Write-Error "lichess-bot venv not found: $Python" }
$rev = (git -C $LBot rev-parse --short HEAD).Trim()
if ($rev -ne $LBotRev) { Write-Warning "lichess-bot is at $rev, not the pinned $LBotRev." }

$power = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'power_check.ps1')
if ($LASTEXITCODE -ne 0) { $power | ForEach-Object { Write-Warning "power: $_" } }

New-Item -ItemType Directory -Force (Join-Path $Data 'bot_games') | Out-Null
New-Item -ItemType Directory -Force (Join-Path $Data 'bot_logs')  | Out-Null
$log = Join-Path $Data ("bot_logs\bot-{0}.log" -f (Get-Date -Format 'yyyy-MM-dd_HHmmss'))

$awake = Start-Process powershell.exe -WindowStyle Hidden -PassThru `
    -ArgumentList '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $PSScriptRoot 'keep_awake.ps1')
Write-Output "Bot starting (engine 1168e89, Normal priority). Log: $log"
Write-Output "Ctrl-C: finish the current game, then stop. Ctrl-C again: stop now."
Push-Location $LBot
try {
    & $Python lichess-bot.py --config $Config --logfile $log
} finally {
    Pop-Location
    if ($awake -and -not $awake.HasExited) { Stop-Process -Id $awake.Id -Force }
    Write-Output "Bot stopped."
}
