param(
    [string]$Qt = 'C:/Qt/6.8.3/mingw_64',
    [string]$Compiler = 'C:/Qt/Tools/mingw1310_64'
)
$ErrorActionPreference = 'Stop'
$previous = $env:PATH
$platform = $env:QT_QPA_PLATFORM
$fonts = $env:QT_QPA_FONTDIR
Push-Location "$PSScriptRoot/../.."
try {
    $env:PATH = "$Qt/bin;$Compiler/bin;$previous"
    cmake -S . -B build-qt -G Ninja -DCMAKE_BUILD_TYPE=Release -DRFID_OTK=ON "-DCMAKE_PREFIX_PATH=$Qt"
    if ($LASTEXITCODE) { throw 'Configure failed' }
    cmake --build build-qt -j 4
    if ($LASTEXITCODE) { throw 'Build failed' }
    ctest --test-dir build-qt --output-on-failure
    if ($LASTEXITCODE) { throw 'Tests failed' }
    $dir = 'build-qt/portable'
    New-Item -ItemType Directory -Force $dir | Out-Null
    if (Test-Path build-fw/d1_mini/default/reader.bin) {
        & "$PSScriptRoot/package.ps1"
        & ./build-qt/esp-rc-cli.exe inspect --input "$dir/firmware/0.16.0/default/manifest.json"
        if ($LASTEXITCODE) {throw 'Package verification failed'}
    }
    Copy-Item build-qt/ESP-RC-Flasher.exe,build-qt/esp-rc-cli.exe,build-qt/otk.exe,build-qt/otk-cli.exe,build-qt/rfid.dll -Destination $dir
    & "$Qt/bin/windeployqt.exe" --release --no-translations --no-opengl-sw --compiler-runtime "$dir/ESP-RC-Flasher.exe" "$dir/esp-rc-cli.exe"
    if ($LASTEXITCODE) { throw 'Qt deployment failed' }
    Copy-Item "$Qt/plugins/platforms/qoffscreen.dll" "$dir/platforms/"
    $env:PATH = "$env:SystemRoot/System32;$env:SystemRoot"
    $env:QT_QPA_PLATFORM = 'offscreen'
    $env:QT_QPA_FONTDIR = "$env:SystemRoot/Fonts"
    $env:QT_QPA_PLATFORM = 'windows'
    & "$dir/esp-rc-cli.exe" otk --profile standard --simulate --output build-qt/portable-test
    if ($LASTEXITCODE) { throw 'CLI smoke test failed' }
    $env:QT_QPA_PLATFORM = 'offscreen'
    Push-Location build-qt
    try {
        & ./portable/ESP-RC-Flasher.exe --self-test --preview | Out-Null
        if ($LASTEXITCODE) { throw 'GUI smoke test failed' }
    } finally { Pop-Location }
} finally {
    $env:QT_QPA_PLATFORM = $platform
    $env:QT_QPA_FONTDIR = $fonts
    $env:PATH = $previous
    Pop-Location
}
