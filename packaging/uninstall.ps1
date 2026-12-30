$ErrorActionPreference = 'Stop'
if (Get-Process bloodyfiles, bloodynotes -ErrorAction SilentlyContinue) {
    'Close Bloodyfiles and Bloodynotes first, then run this again.'
    Start-Sleep 5
    exit 1
}
$here = $PSScriptRoot
$key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Bloodyfiles'
if ((Get-ItemProperty $key -ErrorAction SilentlyContinue).InstallLocation -ne $here) { "Bloodyfiles is not installed in $here."; exit 1 }
$menu = [Environment]::GetFolderPath('Programs')
Remove-Item -LiteralPath "$menu\Bloodyfiles.lnk", "$menu\Bloodynotes.lnk" -ErrorAction SilentlyContinue
foreach ($file in 'bloodyfiles.exe', 'bloodynotes.exe', 'vcruntime140.dll', 'README.txt', 'licenses\Bloodyfiles.txt', 'licenses\Hugeicons.txt') {
    Remove-Item -LiteralPath "$here\$file" -ErrorAction SilentlyContinue
}
Remove-Item $key
Remove-Item -LiteralPath $PSCommandPath
foreach ($folder in "$here\licenses", $here) {
    if (-not (Get-ChildItem -LiteralPath $folder -Force)) { Remove-Item -LiteralPath $folder }
}
'Removed.'
