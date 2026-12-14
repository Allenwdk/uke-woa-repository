# SPDX-License-Identifier: MIT
# Windows PowerShell 5.1. Read only the bounded HCI metadata published by uke_bt.
[CmdletBinding()]
param([switch]$IncludeCommands)

$ErrorActionPreference = 'Stop'
$state = Get-ItemProperty -LiteralPath 'HKLM:\SYSTEM\CurrentControlSet\Services\uke_bt\Parameters'
$trace = $state.BtHciStartup
if ($state.BtInitStep -ne 10 -or $state.BtLastError -ne 0) {
    throw ('Radio initialization failed or is incomplete (step {0}, status 0x{1:X8})' -f
        $state.BtInitStep, $state.BtLastError)
}
if ($trace -isnot [byte[]] -or $trace.Length -ne (16 + 80 * 4)) {
    throw 'No supported BtHciStartup snapshot. Check the driver version and wait for diagnostics.'
}
$d0 = [BitConverter]::ToUInt32($trace, 0)
$count = [BitConverter]::ToUInt32($trace, 4)
$replies = [BitConverter]::ToUInt32($trace, 8)
$flags = [BitConverter]::ToUInt32($trace, 12)
if ($d0 -ne $state.BtD0Entries -or $d0 -eq 0) {
    throw 'The snapshot belongs to a different power transition. Retry after the radio starts.'
}
if ($count -gt 80 -or $replies -gt $count) { throw 'Invalid HCI startup counters' }

$commands = @(
    for ($i = 0; $i -lt $count; $i++) {
        $offset = 16 + 4 * $i
        $eventCode = $trace[$offset + 2]
        $status = $trace[$offset + 3]
        $kind = switch ($eventCode) {
            0    { 'Pending' }
            0x0E { 'Complete' }
            0x0F { 'Status' }
            default { throw "Invalid HCI event at record $i" }
        }
        [pscustomobject]@{
            Index = $i
            Opcode = '0x{0:X4}' -f [BitConverter]::ToUInt16($trace, $offset)
            Event = $kind
            Status = if ($eventCode) { '0x{0:X2}' -f $status }
        }
    }
)
$pending = @($commands | Where-Object Event -eq 'Pending')
if ($count - $pending.Count -ne $replies) { throw 'HCI response count mismatch' }
$result = [ordered]@{
    D0 = $d0
    InitAttempts = $state.BtInitAttempts
    UnmatchedInitEvents = $state.BtUnmatchedReplies
    CommandsRecorded = $count
    ResponsesRecorded = $replies
    ControllerLeBit = [bool]($flags -band 1)
    HostLeEnableRequested = [bool]($flags -band 2)
    HostSupportWriteSucceeded = [bool]($flags -band 4)
    ExtendedPageOneLeBitObserved = [bool]($flags -band 8)
    LeFeaturesRead = [bool]($flags -band 16)
    Pending = $pending
    NonzeroStatus = @($commands | Where-Object { $_.Status -and $_.Status -ne '0x00' })
}
if ($IncludeCommands) { $result.Commands = $commands }
[pscustomobject]$result
