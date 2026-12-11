param(
    [switch]$Uninstall
)

$ErrorActionPreference = "Stop"
$installDir = Join-Path $env:LOCALAPPDATA "Programs\Drawmee"
$startMenuLnk = Join-Path ([Environment]::GetFolderPath("Programs")) "Drawmee.lnk"
$desktopLnk = Join-Path ([Environment]::GetFolderPath("Desktop")) "Drawmee.lnk"
$regPath = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Drawmee"

if ($Uninstall) {
    Remove-Item -Force -ErrorAction SilentlyContinue $startMenuLnk, $desktopLnk
    Remove-Item -Recurse -Force -ErrorAction SilentlyContinue $regPath, $installDir
    exit 0
}

$sourceDir = Split-Path -Parent $MyInvocation.MyCommand.Path
New-Item -ItemType Directory -Force -Path $installDir | Out-Null
Copy-Item -Force (Join-Path $sourceDir "Drawmee.exe") (Join-Path $installDir "Drawmee.exe")
if (Test-Path (Join-Path $sourceDir "assets")) {
    Copy-Item -Recurse -Force (Join-Path $sourceDir "assets") (Join-Path $installDir "assets")
}
Copy-Item -Force (Join-Path $sourceDir "Install-Drawmee.ps1") (Join-Path $installDir "Install-Drawmee.ps1")

$wsh = New-Object -ComObject WScript.Shell
foreach ($lnkPath in @($startMenuLnk, $desktopLnk)) {
    $sc = $wsh.CreateShortcut($lnkPath)
    $sc.TargetPath = Join-Path $installDir "Drawmee.exe"
    $sc.WorkingDirectory = $installDir
    $sc.IconLocation = (Join-Path $installDir "Drawmee.exe") + ",0"
    $sc.Description = "Drawmee - Native Windows 11 Liquid Glass Paint Studio"
    $sc.Save()
}

New-Item -Path $regPath -Force | Out-Null
Set-ItemProperty -Path $regPath -Name "DisplayName" -Value "Drawmee"
Set-ItemProperty -Path $regPath -Name "DisplayVersion" -Value "1.0.0"
Set-ItemProperty -Path $regPath -Name "Publisher" -Value "Abhinav"
Set-ItemProperty -Path $regPath -Name "DisplayIcon" -Value (Join-Path $installDir "Drawmee.exe")
Set-ItemProperty -Path $regPath -Name "InstallLocation" -Value $installDir
Set-ItemProperty -Path $regPath -Name "UninstallString" -Value "powershell.exe -NoProfile -ExecutionPolicy Bypass -File `"$installDir\Install-Drawmee.ps1`" -Uninstall"
Set-ItemProperty -Path $regPath -Name "NoModify" -Value 1 -Type DWord
Set-ItemProperty -Path $regPath -Name "NoRepair" -Value 1 -Type DWord

Start-Process -FilePath (Join-Path $installDir "Drawmee.exe") -WorkingDirectory $installDir
