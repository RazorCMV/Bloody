param([string]$Target = "$env:LOCALAPPDATA\Programs\Bloodyfiles", [switch]$CopyOnly)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force $Target | Out-Null
foreach ($file in 'bloodyfiles.exe', 'bloodynotes.exe', 'vcruntime140.dll', 'uninstall.ps1', 'README.txt') {
    Copy-Item -LiteralPath "$PSScriptRoot\$file" -Destination $Target -Force
}
Copy-Item -LiteralPath "$PSScriptRoot\licenses" -Destination $Target -Recurse -Force
if ($CopyOnly) { "Copied to $Target"; return }

$menu = [Environment]::GetFolderPath('Programs')
$shell = New-Object -ComObject WScript.Shell
foreach ($app in 'Bloodyfiles', 'Bloodynotes') {
    $link = $shell.CreateShortcut("$menu\$app.lnk")
    $link.TargetPath = "$Target\$($app.ToLower()).exe"
    $link.WorkingDirectory = $Target
    $link.Save()
}
$key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Bloodyfiles'
New-Item -Force $key | Out-Null
Set-ItemProperty $key DisplayName 'Bloodyfiles'
Set-ItemProperty $key DisplayVersion '@VERSION@'
Set-ItemProperty $key DisplayIcon "$Target\bloodyfiles.exe"
Set-ItemProperty $key InstallLocation $Target
Set-ItemProperty $key UninstallString "powershell -NoProfile -ExecutionPolicy Bypass -File `"$Target\uninstall.ps1`""
"Installed to $Target. Find Bloodyfiles and Bloodynotes in the Start menu."
