# SPDX-License-Identifier: MIT
# Pure-ASCII installer for uke_ppm_pep on Xiaomi Pad 7 (NO reboot).
param(
    [ValidateSet("0", "1")]
    [int]$ReadOnlyProbe = 0
)

$ErrorActionPreference = "Stop"
$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
$sys = Join-Path $dir "uke_ppm_pep.sys"
$inf = Join-Path $dir "uke_ppm_pep.inf"
$cat = Join-Path $dir "uke_ppm_pep.cat"

foreach ($f in @($sys, $inf, $cat)) {
    if (-not (Test-Path $f)) {
        throw "Missing package file: $f"
    }
}
foreach ($f in @($sys, $cat)) {
    $sig = Get-AuthenticodeSignature $f
    Write-Host ("[SIG] {0}: Status={1} Subject={2}" -f (Split-Path -Leaf $f), $sig.Status, $sig.SignerCertificate.Subject)
    if ($sig.Status -ne "Valid") {
        throw "Authenticode signature not Valid for $f (Status=$($sig.Status))"
    }
}

$procKey = "HKLM:\SYSTEM\CurrentControlSet\Control\Processor"
if (-not (Test-Path $procKey)) {
    New-Item -Path $procKey -Force | Out-Null
}
New-ItemProperty -Path $procKey -Name "AllowPepPerfStates" -PropertyType DWord -Value 1 -Force | Out-Null
Write-Host "[REG] Control\Processor\AllowPepPerfStates = 1"

$pnpOut = & pnputil /add-driver $inf 2>&1
$pnpOut | ForEach-Object { Write-Host "[PNPUTIL] $_" }

$addTypeSrc = @"
using System;
using System.Runtime.InteropServices;

public static class UkeRootDevHelper {
    public static readonly Guid GUID_DEVCLASS_SYSTEM = new Guid("4d36e97d-e325-11ce-bfc1-08002be10318");
    public const int DIF_REGISTERDEVICE = 0x00000019;
    public const int SPDRP_HARDWAREID = 0x00000001;
    public const int DICD_GENERATE_ID = 0x00000001;
    public const uint INSTALLFLAG_FORCE = 0x00000001;

    [StructLayout(LayoutKind.Sequential)]
    public struct SP_DEVINFO_DATA {
        public uint cbSize;
        public Guid ClassGuid;
        public uint DevInst;
        public IntPtr Reserved;
    }

    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern IntPtr SetupDiCreateDeviceInfoList(ref Guid ClassGuid, IntPtr hwndParent);

    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern bool SetupDiCreateDeviceInfoW(
        IntPtr DeviceInfoSet,
        string DeviceName,
        ref Guid ClassGuid,
        string DeviceDescription,
        IntPtr hwndParent,
        uint CreationFlags,
        ref SP_DEVINFO_DATA DeviceInfoData);

    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern bool SetupDiSetDeviceRegistryPropertyW(
        IntPtr DeviceInfoSet,
        ref SP_DEVINFO_DATA DeviceInfoData,
        uint Property,
        byte[] PropertyBuffer,
        uint PropertyBufferSize);

    [DllImport("setupapi.dll", SetLastError = true)]
    public static extern bool SetupDiCallClassInstaller(
        uint InstallFunction,
        IntPtr DeviceInfoSet,
        ref SP_DEVINFO_DATA DeviceInfoData);

    [DllImport("setupapi.dll", SetLastError = true)]
    public static extern bool SetupDiDestroyDeviceInfoList(IntPtr DeviceInfoSet);

    [DllImport("newdev.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern bool UpdateDriverForPlugAndPlayDevicesW(
        IntPtr hwndParent,
        string HardwareId,
        string FullInfPath,
        uint InstallFlags,
        out bool bRebootRequired);

    public static bool EnsureRootDeviceAndInstall(string hwId, string infPath) {
        bool reboot = false;
        if (UpdateDriverForPlugAndPlayDevicesW(IntPtr.Zero, hwId, infPath, INSTALLFLAG_FORCE, out reboot)) {
            return reboot;
        }
        int err = Marshal.GetLastWin32Error();
        // ERROR_NO_SUCH_DEVINST = -536870389 (0xE000020B) -> create root devnode first
        Guid cls = GUID_DEVCLASS_SYSTEM;
        IntPtr set = SetupDiCreateDeviceInfoList(ref cls, IntPtr.Zero);
        if (set == new IntPtr(-1)) {
            throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
        }
        try {
            SP_DEVINFO_DATA did = new SP_DEVINFO_DATA();
            did.cbSize = (uint)Marshal.SizeOf(typeof(SP_DEVINFO_DATA));
            if (!SetupDiCreateDeviceInfoW(set, "System", ref cls, "UKE SM7675 Native PPM PEP", IntPtr.Zero, DICD_GENERATE_ID, ref did)) {
                throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
            }
            byte[] idBytes = System.Text.Encoding.Unicode.GetBytes(hwId + "\0\0");
            if (!SetupDiSetDeviceRegistryPropertyW(set, ref did, SPDRP_HARDWAREID, idBytes, (uint)idBytes.Length)) {
                throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
            }
            if (!SetupDiCallClassInstaller(DIF_REGISTERDEVICE, set, ref did)) {
                throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
            }
        } finally {
            SetupDiDestroyDeviceInfoList(set);
        }
        if (!UpdateDriverForPlugAndPlayDevicesW(IntPtr.Zero, hwId, infPath, INSTALLFLAG_FORCE, out reboot)) {
            throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
        }
        return reboot;
    }
}
"@

Add-Type -TypeDefinition $addTypeSrc
$rebootReq = [UkeRootDevHelper]::EnsureRootDeviceAndInstall("ROOT\UKE_PPM_PEP", $inf)
Write-Host "[DEV] Installed ROOT\UKE_PPM_PEP rebootRequired=$rebootReq"

$paramsKey = "HKLM:\SYSTEM\CurrentControlSet\Services\uke_ppm_pep\Parameters"
if (-not (Test-Path $paramsKey)) {
    New-Item -Path $paramsKey -Force | Out-Null
}
New-ItemProperty -Path $paramsKey -Name "ReadOnlyProbe" -PropertyType DWord -Value $ReadOnlyProbe -Force | Out-Null
Write-Host "[REG] uke_ppm_pep\Parameters\ReadOnlyProbe = $ReadOnlyProbe"

try {
    foreach ($alias in @("PROCTHROTTLEMIN", "PROCTHROTTLEMIN1", "PROCTHROTTLEMIN2")) {
        & powercfg.exe /setacvalueindex SCHEME_CURRENT SUB_PROCESSOR $alias 0 | Out-Null
        & powercfg.exe /setdcvalueindex SCHEME_CURRENT SUB_PROCESSOR $alias 0 | Out-Null
    }
    & powercfg.exe /setactive SCHEME_CURRENT | Out-Null
    Write-Host "[PWR] Set PROCTHROTTLEMIN / 1 / 2 = 0% (AC & DC) on SCHEME_CURRENT"
} catch {
    Write-Warning ("[PWR] Skipped powercfg min-perf update: " + $_.Exception.Message)
}

Get-PnpDevice | Where-Object { $_.InstanceId -like "ROOT\*UKE_PPM_PEP*" -or $_.HardwareID -contains "ROOT\UKE_PPM_PEP" } |
    Select-Object InstanceId, Status, Problem, FriendlyName | Format-Table -AutoSize

Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Services\uke_ppm_pep" -ErrorAction SilentlyContinue |
    Select-Object Start, Type, Group, ErrorControl, ImagePath | Format-List

Get-ItemProperty $paramsKey -ErrorAction SilentlyContinue | Format-List
