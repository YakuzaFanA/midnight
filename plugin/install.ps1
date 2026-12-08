param([switch]$Uninstall, [string]$PluginsRoot = 'C:\Program Files\AIMP\Plugins')

$target = Join-Path $PluginsRoot 'aimp_midnight'
$legacyTarget = Join-Path $PluginsRoot 'aimp_spotify'
$legacyDll = Join-Path $PluginsRoot 'aimp_spotify.dll'
$dll = @('aimp_midnight.dll', 'build\aimp_midnight.dll') | ForEach-Object { Join-Path $PSScriptRoot $_ } | Where-Object { Test-Path $_ } | Select-Object -First 1

if ($PluginsRoot -eq 'C:\Program Files\AIMP\Plugins') {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    if (-not (New-Object Security.Principal.WindowsPrincipal $identity).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        Write-Error 'Run this from an administrator PowerShell.'
        exit 1
    }
    if (Get-Process AIMP -ErrorAction SilentlyContinue) {
        Write-Error 'Close AIMP first.'
        exit 1
    }
}

if ($Uninstall) {
    Remove-Item $target, $legacyTarget, $legacyDll -Recurse -Force -ErrorAction SilentlyContinue
    Write-Output 'Removed.'
    exit 0
}

if (-not $dll) {
    Write-Error 'Build the plugin first: plugin\build.bat'
    exit 1
}
Remove-Item $legacyTarget, $legacyDll -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $target | Out-Null
Copy-Item $dll $target -Force
Write-Output "Installed to $target. Start AIMP and check Plugins in its settings."
