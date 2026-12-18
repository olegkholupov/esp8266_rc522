param([ValidateSet("default","polling")][string]$Profile="default",
      [string]$Sdk="D:/Espressif/ESP8266_NONOS_SDK")
$ErrorActionPreference='Stop'
Push-Location "$PSScriptRoot/../.."
try {
    $out="build-qt/portable/firmware/0.16.0/$Profile"
    New-Item -ItemType Directory -Force $out | Out-Null
    $boot=[IO.File]::ReadAllBytes("$Sdk/bin/boot_v1.7.bin")
    $boot[2]=2 # DIO
    $boot[3]=0x40 # map 4, 40 MHz
    [IO.File]::WriteAllBytes("$out/boot.bin",$boot)
    Copy-Item "$Sdk/bin/esp_init_data_default_v08.bin" "$out/phy.bin"
    Copy-Item "build-fw/d1_mini/$Profile/reader.bin" "$out/reader.bin"
    $hashes=@{}
    foreach ($name in 'boot.bin','phy.bin','reader.bin') {
        $hashes[$name]=(Get-FileHash "$out/$name").Hash.ToLowerInvariant()
    }
    @{format=1;board="d1_mini";map=4;version="0.16.0";profile=$Profile;sha256=$hashes} |
        ConvertTo-Json | Set-Content "$out/manifest.json" -Encoding utf8
} finally {Pop-Location}
