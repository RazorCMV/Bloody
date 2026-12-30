param([ValidateSet('x64', 'arm64')][string]$Arch = 'x64')
$ErrorActionPreference = 'Stop'
$env:PATH = "$env:LOCALAPPDATA\Programs\Blood\bin;$env:PATH"
python "$PSScriptRoot\assets\make_icons.py"

$oldCc = $env:BLOOD_CC
if ($Arch -eq 'arm64') {
    $vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.ARM64 -property installationPath
    if (-not $vs) { throw 'ARM64 needs the Visual Studio component "MSVC ARM64 build tools"' }
    $env:BF_CLANG = if ($env:BLOOD_CC) { $env:BLOOD_CC } else { "$env:ProgramFiles\LLVM\bin\clang.exe" }
    $wrapper = "$env:TEMP\bf-clang-arm64.exe"
    & $env:BF_CLANG -municode -O2 "$PSScriptRoot\packaging\clang-arm64.c" -o $wrapper
    if ($LASTEXITCODE -ne 0) { throw 'the ARM64 compiler wrapper did not build' }
    $env:BLOOD_CC = $wrapper
}

try {
    foreach ($app in 'bloodynotes', 'bloodyfiles') {
        Push-Location "$PSScriptRoot\$app"
        if ($Arch -eq 'arm64') {
            $exe = "$app-arm64.exe"
            cmd /c "call `"$vs\VC\Auxiliary\Build\vcvarsall.bat`" x64_arm64 >nul && blood build $app.main --release --target aarch64-pc-windows-msvc -o $exe"
        } else {
            $exe = "$app.exe"
            blood build "$app.main" --release -o $exe
        }
        if ($LASTEXITCODE -ne 0) { Pop-Location; throw "$app did not build" }
        python "$PSScriptRoot\assets\stamp_icon.py" $exe "$PSScriptRoot\assets\$app.ico"
        Pop-Location
    }
} finally {
    $env:BLOOD_CC = $oldCc
}
