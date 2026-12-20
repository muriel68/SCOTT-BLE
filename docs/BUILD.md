# Build from source

Use ESP-IDF v5.5.4 with the ESP32-S3 toolchain. Start the ESP-IDF terminal from the repository root. The release configuration is preserved in `sdkconfig.release` and includes the microphone and optional UART flags.

```powershell
Set-Location firmware/mission23_usb_cdc
Copy-Item sdkconfig.release sdkconfig
idf.py -B build build
```

The pinned component dependencies are in `main/idf_component.yml` and `dependencies.lock`. Build outputs include `build/flash_args` and the application binary. The original firmware used an installed SDK that reported `v5.5.4-dirty`; timestamps, source identity and SDK differences mean a rebuild can have a different binary hash. Use the archived image for initial testing.

The static Mini 0.19.6 source is in `tools/scott-mini`. From the repository root with Node.js installed:

```powershell
node tools/scott-mini/build.cjs --out _site
```

The generated site can be hosted on HTTPS for Bluefy. Different origins use separate browser storage and Bluetooth permissions. The existing hosted [Mini](https://muriel68.github.io/SCOTT/) is available for the phone setup. Original source commit identifiers and firmware checksums are recorded in `release-manifest.json`. Historical development fixtures are omitted from this standalone snapshot.

## Offline regression checks

The six included controller adapter tests run on a PC with Python 3 and a native C compiler. From a Visual Studio Developer PowerShell, at the repository root:

```powershell
$env:CC = 'cl'
python -m unittest discover -s firmware/mission23_usb_cdc/tests -p 'test_*.py'
```

These use simulated transports and worker states, including BLE commands with no touchscreen connected. They exercise routing and rejection gates without accessing hardware.

Run the included Mini tests from the repository root with Node.js installed:

```powershell
Get-ChildItem tools/scott-mini/test_*.cjs | ForEach-Object {
    node $_.FullName
    if ($LASTEXITCODE -ne 0) { throw "Test failed: $($_.Name)" }
}
```

The ten Mini suites cover protocol, fingerprinted profiles, recovery, reconnect, correlated readback, fault handling, scheduling, spectrum framing and static site packaging.
