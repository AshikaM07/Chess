# Keeps Windows from going to sleep while this script runs. tools/sprt.sh
# starts it for the duration of a match and stops it afterwards; Windows
# drops the request as soon as this process exits, so nothing lingers.
# Does not prevent sleep from a closed laptop lid or a manual Sleep.
$sig = '[DllImport("kernel32.dll")] public static extern uint SetThreadExecutionState(uint esFlags);'
$api = Add-Type -MemberDefinition $sig -Name KeepAwake -Namespace Sprt -PassThru

$ES_CONTINUOUS = [uint32]"0x80000000"
$ES_SYSTEM_REQUIRED = [uint32]"0x00000001"
if ($api::SetThreadExecutionState($ES_CONTINUOUS -bor $ES_SYSTEM_REQUIRED) -eq 0) {
    Write-Error "SetThreadExecutionState failed; the machine may still sleep."
    exit 1
}
Write-Output "keep-awake active"
while ($true) { Start-Sleep -Seconds 60 }
