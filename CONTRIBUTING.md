# Contributing

Fork this repository and make your changes on a branch. Send a pull request explaining the intended behaviour and the offline checks that pass. Ideas, documentation fixes, compatibility findings and hardware observations are all welcome.

Start with the [build and test guide](docs/BUILD.md). Run the offline checks before touching hardware. Preserve captured USB framing, established pacing, independent readback and exact restoration. Treat a fresh configuration and live fingerprint as essential to any edit. Avoid automatic compensation, blind writes, stale replay and Save/Store changes. New protocol research belongs in an isolated, reviewed experiment.

For a bug report, include controller and Mini version, ESP32 board revision, DSP model and firmware, what you did and what happened. Distinguish simulation, bench observations and vehicle testing. If the issue concerns a tune or loss of control, include a sanitised diagnostic export and the relevant status. Remove personal information, device identifiers and private tune data before attaching logs to a public issue.

Good initial areas for contributions include BLE authentication, reconnect and cold-start evidence, clearer baseline diagnostics, accessibility and phone UI testing. Keep unqualified hardware configurations read-only until the verification checks establish the current session.
