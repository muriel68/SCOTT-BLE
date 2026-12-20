# Flash the controller

The archive is for ESP32-S3 N16R8 with 16 MB DIO flash at 40 MHz. Back up any existing ESP32 firmware and settings you need to retain. Disconnect the DSP and optional peripherals while programming.

1. Install Python 3 and esptool 4.x. Connect the USB-to-UART programming port and check its assigned COM port in Device Manager. Install the matching USB-to-UART driver if needed.

   ```powershell
   py -m pip install 'esptool>=4,<5'
   ```

2. Extract [scott-controller-0.20.1.zip](../releases/scott-controller-0.20.1.zip). Open PowerShell in the extracted directory containing `flash_args`. Compare `Get-FileHash .\scott_usb_cdc.bin` with the hash below.

   `0d0c5c1742232fd184e2872414bd57aeeee5e06af6d4b3300aeb884500f83637`

3. Close serial monitors and replace COM9 with your board's actual port.

   ```powershell
   py -m esptool --chip esp32s3 --port COM9 --baud 460800 --before default_reset --after hard_reset write_flash "@flash_args"
   ```

The archive supplies the bootloader, partition table and application at offsets 0x0, 0x8000 and 0x10000 respectively. If connection fails, verify the data cable and programming port, use the board's documented BOOT/RESET sequence or reduce the flashing baud to 115200.

After flashing, check the controller's UART0 boot log at 115200 baud and confirm the version. Check that Bluefy discovers `SCOTT-M30` while the DSP is disconnected. Connect the DSP after completing the hardware checks. Back up and configure the MATCH using PC-Tool, close PC-Tool and use Mini to verify the preset and baseline before editing.

[Espressif esptool 4 documentation](https://docs.espressif.com/projects/esptool/en/release-v4/esp32s3/esptool/index.html) · [Firmware manifest](../release-manifest.json)
