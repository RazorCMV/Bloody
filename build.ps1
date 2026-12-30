$ErrorActionPreference = 'Stop'
$env:PATH = "$env:LOCALAPPDATA\Programs\Blood\bin;$env:PATH"
python "$PSScriptRoot\assets\make_icons.py"
foreach ($app in 'bloodynotes', 'bloodyfiles') {
    Push-Location "$PSScriptRoot\$app"
    blood build "$app.main" --release -o "$app.exe"
    if ($LASTEXITCODE -ne 0) { Pop-Location; throw "$app did not build" }
    python "$PSScriptRoot\assets\stamp_icon.py" "$app.exe" "$PSScriptRoot\assets\$app.ico"
    Pop-Location
}
