# SPDX-License-Identifier: MIT
# Run in Windows PowerShell 5.1 on the Pad with an awake, already paired BLE mouse.
[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [ValidateNotNullOrEmpty()]
    [string]$Name,
    [ValidateRange(1, 60)]
    [int]$TimeoutSeconds = 15
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Runtime.WindowsRuntime
$adapterType = [Windows.Devices.Bluetooth.BluetoothAdapter,Windows.Devices.Bluetooth,ContentType=WindowsRuntime]
$radioType = [Windows.Devices.Radios.Radio,Windows.System.Devices,ContentType=WindowsRuntime]
$deviceType = [Windows.Devices.Bluetooth.BluetoothLEDevice,Windows.Devices.Bluetooth,ContentType=WindowsRuntime]
$cacheMode = [Windows.Devices.Bluetooth.BluetoothCacheMode,Windows.Devices.Bluetooth,ContentType=WindowsRuntime]
$resultType = [Windows.Devices.Bluetooth.GenericAttributeProfile.GattDeviceServicesResult,Windows.Devices.Bluetooth,ContentType=WindowsRuntime]
$asTask = [System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object {
    $_.Name -eq 'AsTask' -and $_.IsGenericMethod -and
    $_.GetGenericArguments().Count -eq 1 -and $_.GetParameters().Count -eq 1 -and
    $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation' + [char]96 + '1'
}

function Wait-BleOperation($Operation, [type]$ResultType) {
    $task = $asTask.MakeGenericMethod($ResultType).Invoke($null, @($Operation))
    if (!$task.Wait([TimeSpan]::FromSeconds($TimeoutSeconds))) {
        $Operation.Cancel()
        throw "$($ResultType.Name) timed out after $TimeoutSeconds seconds"
    }
    $task.Result
}

$adapter = Wait-BleOperation ($adapterType::GetDefaultAsync()) $adapterType
if (!$adapter) { throw 'No default Bluetooth adapter' }
$radio = Wait-BleOperation ($adapter.GetRadioAsync()) $radioType
if (!$radio -or $radio.State -ne 'On') { throw 'Bluetooth radio is off or unavailable' }
if (!$adapter.IsLowEnergySupported -or !$adapter.IsCentralRoleSupported) {
    throw "BLE unavailable (LE=$($adapter.IsLowEnergySupported), Central=$($adapter.IsCentralRoleSupported))"
}

$nodes = @(Get-PnpDevice -PresentOnly -Class Bluetooth | Where-Object {
    $_.Service -eq 'BthLEEnum' -and $_.FriendlyName -eq $Name
})
if ($nodes.Count -ne 1 -or $nodes[0].Status -ne 'OK') {
    throw "Expected one healthy Bluetooth LE device named $Name, found $($nodes.Count) matching nodes"
}
$address = ($nodes[0] | Get-PnpDeviceProperty -KeyName DEVPKEY_Bluetooth_DeviceAddress).Data
$container = ($nodes[0] | Get-PnpDeviceProperty -KeyName DEVPKEY_Device_ContainerId).Data
if ($address -notmatch '^[0-9a-f]{12}$' -or !$container -or $container -eq [guid]::Empty) {
    throw 'Missing Bluetooth address or device container'
}
$device = Wait-BleOperation ($deviceType::FromBluetoothAddressAsync([Convert]::ToUInt64($address, 16))) $deviceType
if (!$device) { throw 'No Bluetooth LE endpoint for this mouse' }
try {
    if ($device.Name -ne $Name -or !$device.DeviceInformation.Pairing.IsPaired) {
        throw 'The selected endpoint does not match the paired mouse'
    }
    $initial = $device.ConnectionStatus
    $result = Wait-BleOperation ($device.GetGattServicesAsync($cacheMode::Uncached)) $resultType
    try {
        if ($result.Status -ne 'Success') { throw "Uncached GATT query failed ($($result.Status))" }
        if ($result.Services.Uuid -notcontains [guid]'00001812-0000-1000-8000-00805f9b34fb') {
            throw 'HID service missing from the live GATT response'
        }
        $mice = @(Get-PnpDevice -PresentOnly -Class Mouse | Where-Object {
            $_.Service -eq 'mouhid' -and $_.Status -eq 'OK'
        } | Get-PnpDeviceProperty -KeyName DEVPKEY_Device_ContainerId | Where-Object Data -eq $container)
        if (!$mice.Count -or $device.ConnectionStatus -ne 'Connected') {
            throw "Mouse input unavailable (connected=$($device.ConnectionStatus), mouhid=$($mice.Count))"
        }
        "UKE_BT_BLE_MOUSE=PASS initial=$initial current=Connected GATT=Success HID=1812 mouhid=$($mice.Count)"
    } finally {
        foreach ($service in $result.Services) { $service.Dispose() }
    }
} finally {
    $device.Dispose()
}
