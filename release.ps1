param([switch]$NewKey, [string]$KeyFile = "$env:USERPROFILE\.bloodyfiles-release-key.xml", [string]$Url,
      [string]$Dist = "$PSScriptRoot\dist", [ValidateSet('x64', 'arm64')][string]$Arch = 'x64')
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
if ($NewKey) {
    if (Test-Path -LiteralPath $KeyFile) { throw "There is already a key at $KeyFile; it was left alone." }
    $rsa = New-Object System.Security.Cryptography.RSACng 3072
    Set-Content -LiteralPath $KeyFile -Value $rsa.ToXmlString($true) -NoNewline
    "Key written to $KeyFile. Keep a copy somewhere safe, and keep it private."
    return
}
$version = [regex]::Match((Get-Content -Raw "$root\bloodyfiles\package.blood"), 'version: "([^"]+)"').Groups[1].Value
if (-not $Url) { $Url = "$(Get-Content -Raw "$root\packaging\update-url.txt" -ErrorAction SilentlyContinue)".Trim() }
$rsa = $null
# The update manifest names one ZIP, the x64 one, so ARM64 builds never look for updates.
if ($Arch -eq 'x64' -and $Url -and (Test-Path -LiteralPath $KeyFile)) {
    $rsa = New-Object System.Security.Cryptography.RSACng
    $rsa.FromXmlString((Get-Content -Raw -LiteralPath $KeyFile))
}
$n = '0'; $e = '0'; $nLen = 0; $eLen = 0; $built = ''
if ($rsa) {
    $public = $rsa.ExportParameters($false)
    $n = ($public.Modulus | ForEach-Object { $_ }) -join ','; $nLen = $public.Modulus.Length
    $e = ($public.Exponent | ForEach-Object { $_ }) -join ','; $eLen = $public.Exponent.Length
    $built = $Url
}
Set-Content "$root\bloodyfiles\win\update_key.h" @"
// Written by release.ps1. With no address and no key, the program never looks for updates.
#define BF_VERSION "$version"
#define BF_UPDATE_URL "$built"
static const unsigned char BF_KEY_E[] = { $e };
static const unsigned char BF_KEY_N[] = { $n };
#define BF_KEY_E_LEN $eLen
#define BF_KEY_N_LEN $nLen
"@
# Without this the programs need a processor with AVX2 (2013 or later).
if ($Arch -eq 'x64') { $env:BLOOD_CPU = 'x86-64' }
& "$root\build.ps1" -Arch $Arch
$name = if ($Arch -eq 'arm64') { "Bloodyfiles-$version-arm64" } else { "Bloodyfiles-$version" }
$suffix = if ($Arch -eq 'arm64') { '-arm64' } else { '' }
$out = "$Dist\$name"
if (Test-Path -LiteralPath $out) { Remove-Item -LiteralPath $out -Recurse }
New-Item -ItemType Directory -Force "$out\licenses" | Out-Null
foreach ($app in 'bloodyfiles', 'bloodynotes') { Copy-Item "$root\$app\$app$suffix.exe" "$out\$app.exe" }
Copy-Item "$root\packaging\Install.cmd", "$root\packaging\uninstall.ps1" $out
foreach ($file in 'install.ps1', 'README.txt') {
    (Get-Content -Raw "$root\packaging\$file").Replace('@VERSION@', $version) | Set-Content -NoNewline "$out\$file"
}
Copy-Item "$root\LICENSE" "$out\licenses\Bloodyfiles.txt"
Copy-Item "$root\bloodyfiles\LICENSE-HUGEICONS" "$out\licenses\Hugeicons.txt"
$runtime = Get-ChildItem "${env:ProgramFiles(x86)}\Microsoft Visual Studio\*\*\VC\Redist\MSVC\*\$Arch\Microsoft.VC*.CRT\vcruntime140.dll",
    "$env:ProgramFiles\Microsoft Visual Studio\*\*\VC\Redist\MSVC\*\$Arch\Microsoft.VC*.CRT\vcruntime140.dll" -ErrorAction SilentlyContinue |
    Sort-Object { $_.VersionInfo.FileVersionRaw } | Select-Object -Last 1
if (-not $runtime) { throw 'vcruntime140.dll was not found in the Visual Studio redistributable folders' }
Copy-Item -LiteralPath $runtime.FullName $out
Compress-Archive -Path "$out\*" -DestinationPath "$out.zip" -Force
Remove-Item -LiteralPath $out -Recurse
Get-Item "$out.zip" | ForEach-Object { "$($_.FullName)  $([math]::Round($_.Length / 1MB, 2)) MB" }
$hash = (Get-FileHash "$out.zip").Hash.ToLower()
$hash
if ($rsa) {
    $text = [Text.Encoding]::ASCII.GetBytes("version=$version`nfile=Bloodyfiles-$version.zip`nsha256=$hash`n")
    [IO.File]::WriteAllBytes("$Dist\manifest.txt", $text)
    [IO.File]::WriteAllBytes("$Dist\manifest.sig", $rsa.SignData($text, [Security.Cryptography.HashAlgorithmName]::SHA256,
        [Security.Cryptography.RSASignaturePadding]::Pkcs1))
    "Signed. Upload the ZIP, manifest.txt and manifest.sig to $Url"
} else {
    'Built without automatic updates (see README.md).'
}
