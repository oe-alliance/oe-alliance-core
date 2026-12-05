$ErrorActionPreference = 'Stop'
try {
    if (Test-Path -LiteralPath (Join-Path (Split-Path -Parent $PSScriptRoot) 'Start-SD-Recovery.cmd')) {
        throw 'Run Start-SD-Recovery.cmd on the card first, then use the desktop copy.'
    }
    $adb = Join-Path $PSScriptRoot 'adb\adb.exe'
    $files = @('aml_autoscript', 'cfgload', 'kernel.img', 'dtb.img')
    $expected = @(Get-Content -LiteralPath (Join-Path $PSScriptRoot 'C20-ORM.ID'))
    if ($expected.Count -ne $files.Count) { throw 'Incomplete recovery manifest. Copy the helper again.' }
    for ($i = 0; $i -lt $files.Count; $i++) {
        $pattern = '^[a-f0-9]{64}  ' + [regex]::Escape($files[$i]) + '$'
        if ($expected[$i] -cnotmatch $pattern) { throw 'Invalid recovery manifest. Copy the helper again.' }
    }
    $address = (Read-Host 'GT Combo IPv4 address (Android Settings > Network)').Trim()
    $parsed = $null
    if ($address -notmatch '^\d{1,3}(\.\d{1,3}){3}$' -or ![Net.IPAddress]::TryParse($address, [ref]$parsed) -or $parsed.ToString() -ne $address) {
        throw 'Enter the four-part IPv4 address shown by the receiver.'
    }
    $serial = $address + ':5555'
    Write-Host 'Allow USB debugging on the TV if prompted.'
    & $adb connect $serial
    $until = (Get-Date).AddSeconds(75)
    do {
        $ErrorActionPreference = 'Continue'
        $state = & $adb -s $serial get-state 2>$null
        $ErrorActionPreference = 'Stop'
        if ($LASTEXITCODE -eq 0 -and $state -eq 'device') { break }
        Start-Sleep -Seconds 2
    } while ((Get-Date) -lt $until)
    if ($state -ne 'device') { throw 'Android did not authorise this PC. Check the TV prompt and the network address.' }
    $model = & $adb -s $serial shell getprop ro.product.model
    if ($LASTEXITCODE -ne 0 -or "$model".Trim() -ne 'GTCOMBO') { throw "Expected GT Combo (C20). Android reported: $model" }
    $volumes = @(& $adb -s $serial shell sm list-volumes public)
    if ($LASTEXITCODE -ne 0) { throw 'Unable to read the removable volumes on the receiver.' }
    $matchesFound = 0
    foreach ($volume in $volumes) {
        if ($volume.Trim() -notmatch '^public:179,\d+\s+mounted\s+([a-fA-F0-9]{4}-[a-fA-F0-9]{4})$') { continue }
        $mount = '/storage/' + $Matches[1]
        $marker = @(& $adb -s $serial shell "cat $mount/C20-ORM.ID" 2>$null)
        if ($LASTEXITCODE -ne 0 -or ($marker -join "`n") -cne ($expected -join "`n")) { continue }
        $actual = @(& $adb -s $serial shell "cd $mount && sha256sum aml_autoscript cfgload kernel.img dtb.img")
        if ($LASTEXITCODE -eq 0 -and ($actual -join "`n") -ceq ($expected -join "`n")) { $matchesFound++ }
    }
    if ($matchesFound -ne 1) { throw 'Could not verify one matching recovery card. Insert the card used to copy this helper, then try again.' }
    Write-Host 'C20 recovery files verified. Requesting a one-time SD recovery start.'
    & $adb -s $serial reboot update
    if ($LASTEXITCODE -ne 0) { throw 'Android did not accept the reboot request.' }
    Write-Host 'Recovery start requested. Check the TV for Back up eMMC.'
} catch {
    Write-Host $_.Exception.Message
    exit 1
}
