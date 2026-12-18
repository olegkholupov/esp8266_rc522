param(
    [ValidatePattern('^[a-z0-9_]+$')][string]$Board = 'd1_mini',
    [ValidatePattern('^[a-z0-9_]+$')][string]$Configuration = 'default',
    [switch]$NoEngineering,
    [string]$Python = '',
    [string]$Sdk = "D:/Espressif/ESP8266_NONOS_SDK",
    [string]$Prefix = "$PSScriptRoot/../build-tools/xtensa-lx106-elf/bin/xtensa-lx106-elf-"
)
$ErrorActionPreference = 'Stop'
Push-Location "$PSScriptRoot/.."
try {
    if (!(Test-Path "firmware/boards/$Board/board.h") -or !(Test-Path "firmware/configurations/$Configuration.h")) {
        throw 'Unknown board or configuration'
    }
    $out = "build-fw/$Board/$Configuration"
    New-Item -ItemType Directory -Force $out | Out-Null
    $flags = @('-std=gnu99',"-Ifirmware/boards/$Board",'-Ifirmware','-Isdk/native/include',"-DBSP_CONFIG=$Configuration",'-Os' ,'-mlongcalls','-mtext-section-literals','-ffunction-sections',
        '-fdata-sections','-Ifirmware/esp8266','-Ishared/protocol',"-I$Sdk/include","-I$Sdk/driver_lib/include")
    if (!$NoEngineering) { $flags += "-DRFID_ENABLE_ENGINEERING=1" }
    & "${Prefix}gcc" @flags firmware/esp8266/main.c firmware/esp8266/reader_bus.c firmware/drivers/mfrc522.c firmware/src/lab.c firmware/src/npart.c firmware/src/watch.c firmware/src/dispatcher.c shared/protocol/wire.c -nostdlib "-L$Sdk/lib" "-L$Sdk/ld" "-T$Sdk/ld/eagle.app.v6.new.1024.app1.ld" "-Wl,-Map=$out/reader.map,--gc-sections,-e,call_user_start,-u,call_user_start,--start-group" -lmain -lpp -lphy -lnet80211 -lwpa -llwip -lcrypto -lhal -lc -lgcc '-Wl,--end-group' -o "$out/reader.elf"
    if ($LASTEXITCODE) { throw 'Firmware build failed' }
    & "${Prefix}size" -A "$out/reader.elf"
    if ($LASTEXITCODE) { throw 'ELF size check failed' }
    if ($Python) {
        & $Python -m esptool --chip esp8266 elf2image --version 2 --flash_size 4MB --flash_freq 40m --flash_mode dio -o "$out/reader.bin" "$out/reader.elf"
        if ($LASTEXITCODE -or (Get-Item "$out/reader.bin").Length -gt 0x6a000) { throw 'Invalid firmware image' }
    }
} finally {
    Pop-Location
}
