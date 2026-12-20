# S.C.O.T.T. — Smart Cabin Optimisation & Tonal Tracking

An independent experimental Bluetooth remote for the MATCH UP 6DSP MK2. An ESP32-S3 hosts the amplifier's native USB connection. S.C.O.T.T. Mini runs in Bluefy on an iPhone or iPad.

**Developer preview: Mini 0.19.6 and controller 0.20.1-uart-ui.** Set up and back up the amplifier tune in DSP PC-Tool first. Mini supports verified relative tonal EQ, group gain, presets, EQ bypass, browser-local profiles and an optional live microphone spectrum.

## Getting started

1. Read the [hardware guide](docs/HARDWARE.md) for the dual-USB ESP32-S3, OTG solder jumper and optional microphone.
2. Download the [controller firmware ZIP](releases/scott-controller-0.20.1.zip) and follow the [flashing instructions](docs/FLASHING.md).
3. Install [Bluefy Web BLE Browser](https://apps.apple.com/app/bluefy-web-ble-browser/id1492822055) on your iPhone or iPad.
4. Open [S.C.O.T.T. Mini](https://muriel68.github.io/SCOTT/) inside Bluefy. Allow Bluetooth access, tap Connect and select `SCOTT-M30`.
5. Wait for the active preset, mapping and verified baseline. At low volume, test a small 0.25 dB edit and wait for independent confirmation. Restore the previous value and verify it again.

[Build from source](docs/BUILD.md) | [Version and file hashes](release-manifest.json)

## Development status

BLE phone control has been demonstrated on the original project setup. The current controller build passes offline tests for BLE-only operation, reconnect, presets, readback and fault handling. Full in-car acceptance of this build is pending. This prototype permits unauthenticated BLE access by nearby clients. Use it in a controlled environment with the vehicle parked. Disconnect controller power when finished.

An incompatible or changed tune can trigger a baseline mismatch. Recovery Mode and unverified controls require inspection. Export the diagnostic logs and retain a known-good PC-Tool backup. Profile restoration requires fresh matching fingerprints. Microphone data is for observation. The supported Mini workflow uses relative edits and preserves exact verified originals.

The controller image includes an optional UART display service. For the phone-only setup, leave its display connector disconnected. The firmware and Mini source are provided here as a self-contained snapshot of the development project. S.C.O.T.T. is unaffiliated with Audiotec Fischer, MATCH or Bluefy.

## Join the project

Developers and car-audio enthusiasts are welcome to fork S.C.O.T.T., run the offline tests, report their own bench results and open pull requests. See [Contributing](CONTRIBUTING.md) for the development workflow and useful evidence to include in reports.

SCOTT project code is available under the [MIT licence](LICENSE). External dependencies retain their own licences, documented in [third-party notices](third-party/README.md).

**Developer preview qualification pending:** electrical qualification of the OTG power path and in-car UAT. The hardware guide includes the original controller owner's underside photo.
