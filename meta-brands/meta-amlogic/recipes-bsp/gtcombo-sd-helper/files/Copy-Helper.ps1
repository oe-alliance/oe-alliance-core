$ErrorActionPreference = 'Stop'
try {
    $sourceDir = Join-Path $PSScriptRoot 'C20-Helper'
    $files = @('Start-Recovery.cmd', 'Start-Recovery.ps1', 'C20-ORM.ID', 'adb\adb.exe', 'adb\AdbWinApi.dll', 'adb\AdbWinUsbApi.dll', 'adb\NOTICE.txt', 'adb\source.properties')
    foreach ($file in $files) {
        if (!(Test-Path -LiteralPath (Join-Path $sourceDir $file) -PathType Leaf)) { throw "Missing SD recovery file: $file" }
    }
    $desktop = [Environment]::GetFolderPath('DesktopDirectory')
    $name = 'GT Combo SD Recovery ' + [Guid]::NewGuid().ToString('N').Substring(0, 8)
    $destination = Join-Path $desktop $name
    New-Item -Path $destination -ItemType Directory | Out-Null
    New-Item -Path (Join-Path $destination 'adb') -ItemType Directory | Out-Null
    foreach ($file in $files) {
        Copy-Item -LiteralPath (Join-Path $sourceDir $file) -Destination (Join-Path $destination $file)
    }
    Write-Host "The helper is ready on your desktop in '$name'."
    Write-Host '1. Close this window and safely eject the SD card.'
    Write-Host '2. Insert the card into the GT Combo while Android is running. Enable USB debugging.'
    Write-Host "3. On your desktop, open '$name' and double-click Start-Recovery.cmd."
} catch {
    Write-Host $_.Exception.Message
    exit 1
}
