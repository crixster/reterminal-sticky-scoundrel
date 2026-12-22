## 🚀 Installation

There are two ways to install Scoundrel on the **Seeed Studio reTerminal Sticky**.

### Method 1: Direct Upload via Arduino IDE (Recommended)

Use this method if you want to compile and upload the firmware directly to your reTerminal Sticky using a USB-C cable.

**Requirements:**
- Arduino IDE 2.x
- ESP32 board package by Espressif Systems
- USB-C data cable
- All three project files

**Steps:**

1. Download this repository using **Code → Download ZIP**.
2. Extract the files into a folder named `scoundrel`.
3. Make sure the folder contains:
   - `scoundrel.ino`
   - `scoundrel_art.h`
   - `sleep_wallpaper.h`
4. Open `scoundrel.ino` in Arduino IDE.
5. Under **Tools → Board**, select `ESP32S3 Dev Module`, or the compatible board configuration required by the sketch.
6. Configure the appropriate flash size, PSRAM, partition scheme, and other board settings.
7. Connect your reTerminal Sticky to your computer using a USB-C data cable.
8. Under **Tools → Port**, select the correct COM/serial port.
9. Click **Verify** to compile the firmware.
10. Once compilation succeeds, click **Upload**.
11. Wait for the upload to finish.
12. Restart the reTerminal Sticky if necessary.

✅ **Done!** Scoundrel should now run on your reTerminal Sticky.

> **Note:** Direct upload does not require exporting a `.bin` file or installing Launcher.

---

### Method 2: Install Using bmorcelli/Launcher

Use this method if you prefer to compile the firmware into a `.bin` file and install it through a compatible version of **bmorcelli/Launcher**.

**Requirements:**
- Arduino IDE 2.x
- ESP32 board package by Espressif Systems
- A compatible Launcher installation
- A supported method of transferring the firmware binary

**Steps:**

#### 1. Compile and Export the Firmware

1. Open `scoundrel.ino` in Arduino IDE.
2. Select the correct ESP32-S3 board and firmware settings.
3. Select **Sketch → Export Compiled Binary**.
4. Wait for the compilation to finish.
5. Open the `scoundrel` sketch folder.
6. Locate the exported binary files, either in the sketch folder or its `build` subfolder.

#### 2. Select the Correct BIN File

**✅ Use `scoundrel.ino.bin`**

| File | Use |
|---|---|
| `scoundrel.ino.bin` | ✅ Correct application binary |
| `scoundrel.ino.bootloader.bin` | ❌ Do not select |
| `scoundrel.ino.partitions.bin` | ❌ Do not select |
| `scoundrel.ino.merged.bin` | ⚠️ Only for compatible merged-firmware flashing methods |

The application binary contains the compiled Scoundrel firmware, including the artwork and wallpaper defined in the header files.

You do not need to copy `scoundrel_art.h` or `sleep_wallpaper.h` separately.

#### 3. Install Through Launcher

1. Copy `scoundrel.ino.bin` to the storage location supported by your Launcher installation, such as a microSD card.
2. Start Launcher on your device.
3. Navigate to the firmware installation menu.
4. Locate and select `scoundrel.ino.bin`.
5. Follow the on-screen installation prompts.
6. Wait until flashing completes.
7. Restart the device if necessary.

✅ **Done!** Scoundrel should launch if the firmware and Launcher installation are compatible.

> **Important:** The standard bmorcelli/Launcher documentation does not establish support for the reTerminal Sticky. Confirm that your Launcher build supports this device, its ESP32-S3 hardware, and its firmware partition layout before flashing.

---

## 🔍 Troubleshooting

### Arduino IDE cannot detect the device
- Use a USB-C cable that supports data transfer.
- Try another USB port.
- Confirm that the correct COM/serial port is selected.
- If required, put the ESP32-S3 into download mode.

### Compilation error
- Confirm that all three source files are in the same folder.
- Install any missing Arduino libraries.
- Verify that the selected board and settings match the sketch.

### Cannot find the exported BIN file
- Select **Sketch → Export Compiled Binary**.
- Check the sketch directory and its `build` subfolder.
- Look for the application binary ending in `.ino.bin`.

### Firmware does not boot
- Confirm the firmware was compiled for ESP32-S3.
- Check flash size, PSRAM, and partition settings.
- Verify that your flashing method supports the selected binary format.

---

## 📚 References

- [Seeed Studio reTerminal Sticky](https://github.com/Seeed-Projects/OSHW-reTerminal-Sticky/releases)
- *A potentially unsafe link has been removed*
- [Launcher: Obtaining Binaries](https://github.com/bmorcelli/Launcher/wiki/Obtaining-binaries-to-launch)

## ⚠️ Disclaimer

This is a community Arduino project for the Seeed Studio reTerminal Sticky.

Flashing custom firmware may replace the firmware currently installed on your device. Make sure you have a compatible installation method and a recovery option before proceeding.
