# Timed-match power preconditions (DESIGN.md, timed-match preconditions).
# Prints "OK" and exits 0 if all hold; otherwise prints one line per failure
# and exits 1. Called by sprt.sh before a match starts and at every
# throttle-guard sample.
#
#   - On AC power (Win32_Battery.BatteryStatus: 1 = discharging).
#   - The Windows power plan is "Performance".
#   - ASUS Armoury Crate's operating mode on AC is Performance. Armoury
#     stores it as ThrottleModeOnAC in its ThrottlePlugin\ROG ATKStatus key:
#     1 = Silent, 2 = Performance. Mapping read from its own service log on
#     2026-10-17: at login it applied Mode 1 with thermal policy 2 and the
#     Silent plan; the user's switch to Performance at 19:53 applied Mode 2
#     with thermal policy 0 and the Performance plan (docs/LOG.md).
#   - The lid is open, by proxy: the laptop's internal panel (video output
#     technology 0x80000000, "internal") is an active display. Windows turns
#     the internal panel off when the lid closes. There is no lid sensor
#     readable without administrator rights.
$fail = @()

$battery = (Get-CimInstance Win32_Battery -ErrorAction SilentlyContinue).BatteryStatus
if ($battery -eq 1) { $fail += "on battery (BatteryStatus 1)" }

$plan = (powercfg /getactivescheme) -join ' '
if ($plan -notmatch '\(Performance\)') { $fail += "Windows power plan is not Performance: $plan" }

$key = 'HKLM:\SOFTWARE\ASUS\Armoury Crate Service\ThrottlePlugin\ROG ATKStatus'
if (Test-Path $key) {
    $mode = (Get-ItemProperty $key -ErrorAction SilentlyContinue).ThrottleModeOnAC
    $names = @{ 1 = 'Silent'; 2 = 'Performance' }
    if ($mode -ne 2) {
        $name = if ($names.ContainsKey([int]$mode)) { $names[[int]$mode] } else { "unknown" }
        $fail += "Armoury Crate AC mode is $mode ($name), not 2 (Performance)"
    }
} else {
    $fail += "Armoury Crate mode key not found ($key)"
}

$internal = @(Get-CimInstance -Namespace root\wmi -ClassName WmiMonitorConnectionParams -ErrorAction SilentlyContinue |
    Where-Object { $_.VideoOutputTechnology -eq 2147483648 -and $_.Active })
if ($internal.Count -eq 0) { $fail += "internal display not active (lid closed?)" }

if ($fail.Count -eq 0) { "OK"; exit 0 }
$fail | ForEach-Object { $_ }
exit 1
