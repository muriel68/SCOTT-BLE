# Controller hardware

The original setup uses a dual-USB ESP32-S3-WROOM-1 N16R8, HW678 V6.0.0 (16 MB flash and 8 MB octal PSRAM). Check the actual board markings. Other revisions may route USB power and solder jumpers differently.

```mermaid
flowchart LR
  P[Regulated 5 V USB supply] -->|USB-to-UART port| E[ESP32-S3]
  E -->|Native USB host / OTG| D[MATCH UP 6DSP MK2]
  B[iPhone / Bluefy] <-->|BLE| E
  M[Optional I2S microphone] --> E
  A[Fused 12 V amplifier supply] --> D
```

Use the USB-to-UART port (marked COM on the photographed board) for programming and power. The native OTG port (marked USB) carries the MATCH connection. ESP32-S3 native USB uses GPIO19 for D− and GPIO20 for D+. The DSP has its own fused 12 V supply.

## OTG jumper on the underside

The owner's HW678 V6.0.0 board is shown below. Locate the small rectangular pair of solder pads immediately above the `USB-OTG` silkscreen, near the USB connector. The photograph shows the owner's existing solder work. Match the PCB revision and jumper before modifying a board. Keep adjacent vias and connector solder joints free of solder bridges.

![Owner's actual HW678 underside, showing the USB-OTG jumper above its silkscreen](images/hw678-usb-otg.png)

Once the correct pads are identified, disconnect all power and USB cables. Clean the pads, apply electronics flux and use a fine-tipped soldering iron with a small amount of solder to connect the two pads. Inspect under magnification and check continuity across the bridge. Verify that solder has not connected nearby pads and that the supply rail is free of a short to ground.

Before attaching the amplifier, qualify the controller's native-port VBUS voltage, source current protection, USB-C host-role signalling and reverse-current behaviour. The original owner measured approximately 4.4 V at OTG VBUS with the jumper bridged. That voltage and the HW678 power-path circuitry remain unqualified against the USB specification. Use a compatible, verified host power arrangement. Keep any external 5 V feed to the board isolated from other USB supplies.

[Espressif hardware guide](https://docs.espressif.com/projects/esp-hardware-design-guidelines/en/latest/esp32s3/schematic-checklist.html) · [ESP-IDF USB host](https://docs.espressif.com/projects/esp-idf/en/v5.5.4/esp32s3/api-reference/peripherals/usb_host.html) · [Related dev-board jumper reference](https://github.com/profharris/YD-ESP32-S3_ESP32-S3-WROOM-1_Dev) (confirm the PCB revision).

## Optional microphone

Use a compatible digital I²S MEMS microphone breakout with documented response, such as INMP441. The released controller configuration uses these pins.

| INMP441 breakout | Controller |
| --- | --- |
| VDD | 3.3 V |
| GND | GND |
| SCK/BCLK | GPIO4 |
| WS/LRCLK | GPIO5 |
| SD/DOUT | GPIO6 |
| L/R | GND (left channel) |

Wire with the power removed. Verify the pin labels and required breakout decoupling. The microphone is optional. In Mini, use LIVE to enable the relative spectrum overlay. The 16 kHz sample rate limits analysis to below 8 kHz. The INMP441 has low-frequency roll-off, and the display is an uncalibrated relative spectrum for observation. A flatter response across the desired band may require a different compatible microphone and calibration.

[INMP441 manufacturer datasheet](https://product.tdk.com/system/files/dam/doc/product/sw_piezo/mic/mems-mic/data_sheet/inmp441.pdf)
