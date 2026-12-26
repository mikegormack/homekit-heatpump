# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project Overview

IR Heat Pump (`ir-heatpump`): a HomeKit controller for Toshiba and Daikin heat pumps. An ESP32 sends IR commands
like the original remote and listens to the original remote to stay in sync, or (Daikin only) talks to the indoor
unit's S21 wired port, which also reads the unit's real state and sensors. The connection (IR or S21) is a web
setting. It serves a web page for control, trends and firmware updates, and shows status on an OLED if one is fitted
(the board has none; it mounts inside the heat pump). Targets the ESP32-S3-WROOM-1 (N8). Built on ESP-IDF 5.4.1 with
the HomeKit Accessory Protocol (HAP) SDK.

## Build & Flash Commands

ESP-IDF 5.4.1 is installed at `D:\working\esp32\v5.4.1\esp-idf` (tools in `d:\working\esp32\tools`). From PowerShell:

```powershell
$env:IDF_TOOLS_PATH = 'd:\working\esp32\tools'; . D:\working\esp32\v5.4.1\esp-idf\export.ps1
idf.py build                          # Compile project
idf.py -p COM10 -b 460800 erase_flash # Erase device (first-time only)
idf.py -p COM10 -b 460800 flash       # Flash firmware
idf.py -p COM10 monitor               # View serial output
```

The target is `esp32s3` (set in `sdkconfig.defaults`); the console, flashing and monitor all use the board's native
USB-C (USB Serial/JTAG), so the COM port is the board's own USB port. Changing target means `idf.py set-target ...`,
which regenerates `sdkconfig` from `sdkconfig.defaults` (put lasting settings there). A blank module boot-loops
(USB keeps re-enumerating) until first flashed: hold BOOT while plugging in to flash it. After flashing over USB the
chip can come back up in download mode ("waiting for download", `boot:0x0`): press EN to run the firmware.

VSCode tasks (`.vscode/tasks.json`) also provide these as task shortcuts.

If `idf.py` isn't found after `export.ps1` (it picks up a Python with no IDF environment), also set
`$env:IDF_PYTHON_ENV_PATH='d:\working\esp32\tools\python_env\idf5.4_py3.11_env'` and put its `Scripts` folder first
on `PATH` before running `export.ps1`.

IR protocol, S21 codec and BME280 maths host tests (no ESP-IDF needed):

```bash
cd components/ir/test && g++ -std=c++17 -I.. ../AcProtocol.cpp ../ToshibaProtocol.cpp ../DaikinProtocol.cpp test_protocols.cpp -o test && ./test
cd components/s21/test && g++ -std=c++17 -I.. -I../../ir ../S21Codec.cpp test_s21.cpp -o test && ./test
cd components/sensor/test && g++ -std=c++17 -I.. test_bme280.cpp -o test && ./test
```

## Hardware

KiCad 10 project in `hardware/` (`ir-heatpump.kicad_pro`), started from the thermostat board
(`D:\working\thermostat-pcb`). One A3 schematic sheet:
- Two supply builds, fit one only (both drive +5V directly; each optional part has a `Fit` field):
  - Mains build: PSU kept from the thermostat (PBK-3-5 module, fuse, NTC, MOV, filter: J3 F1 TH1 RV1 L1 PS1 C19 C22
    C23 L2 C20) on a break-off tab (dashed box). No copper crosses either break-off (bridges are bare board, joined
    only for fab): the tab is always cut off and its own nets +5V_PSU / GND_PSU reach +5V / GND only through a cable
    from J7 (tab) to J8 (board), 2-pin JST PH, fitted in the mains build. C21, D11, TP15/16 stay on the main board.
  - S21 build: ~12 V from S21 pin 4 through an SS14 (blocks USB back-feed into the unit) to an LMR50410Y5F-Q1 fixed
    5 V 1 A 2.1 MHz FPWM buck (U5, L3 4.7 uH, C9-C13) to BUCK_5V, then SS14 D7 onto +5V (~4.6 V). D7 is needed: the FPWM
    buck would otherwise sink current from USB and over-volt its input. Needs at least 6.5 V at pin 4. The PSU tab
    is left bare and snapped off.
- AMS1117-3.3 LDO for +3V3; ESP32-S3-WROOM-1 with EN RC + button and BOOT button (GPIO0, also the setup button).
- USB-C on native USB (GPIO19/20) with USBLC6 ESD, 5K1 CC pull-downs, SS14 from VBUS so USB and mains can both be on.
- IR on a 5-pin JST PH cable connector, J2 (1 +5V LED anode, 2 3V3 for the receiver, 3 LED cathode via 100R +
  BSS138 Q4, 4 receiver out with 10K pull-up, 5 GND).
- Daikin S21 port on J6, a 5-pin JST EH wired 1:1 to the indoor unit's S21 header (1 5V ref, used as the 10K pull-up
  for pin 3; 2 data from the unit; 3 data to the unit; 4 ~12 V from the unit, powers the S21 build; 5 GND). One
  BSS138 each way as on the Faikout board (`D:\working\esp32-faikout\PCB\Faikout`), so both directions are inverted;
  PESD5V0 ESD on both lines. 2400 baud 8E2. Never connect it to an S403 port (mains level).
- BME280 on a break-off tab (dashed box), always cut off: its own nets (+3V3_BME, GND_BME, BME_SDA, BME_SCL) reach
  the board only through a cable from J5 (tab) to J4 (1 3V3, 2 SDA, 3 SCL, 4 GND). I2C pull-ups 3K9 on the main
  side. No OLED connector on this board. Solder jumper JP1 on SDO sets the address: 1-2 as made = 0x76, cut and
  bridge 2-3 = 0x77, so two sensors can share the bus.
- PCB (2-layer): one fab panel. Main board 61 x 41 mm with the JST cable connectors on the bottom edge, USB-C and the
  buttons on the top, ESP32 antenna hanging off the left edge; PSU tab below (the thermostat PSU layout kept) and
  sensor tab on the right, joined only by mouse-bite bridges (no copper across). Placed, not yet routed. Design rules
  are in `ir-heatpump.kicad_dru` (mains width/L-N spacing, 6 mm mains to secondary, power and USB widths).
Symbols and most footprints of the PSU come from the shared `mg` library (`D:\working\kicad-lib`, a global library).

Enclosure in `hardware/enclosure/` (see its README): two-part 3D-printed case for the main board only (PSU and sensor
tabs outside), generated by `enclosure.py` with build123d from `hardware/heatmpump.step` and clash-checked against
every main-board part. M3 screws hold the lid at four corner lugs; there are a cable slot on the connector side, a USB-C
opening, an EN pin hole, a flexing setup button, an LED light guide and two mounting tabs. If the board layout
changes, update the board facts at the top of `enclosure.py` and rerun it.

Pins are defined only in `components/iocfg/iocfg.h` and match the schematic: I2C SCL=GPIO4, SDA=GPIO5 (OLED 0x3C,
BME280 0x76), IR TX GPIO17, IR RX GPIO18, S21 RX GPIO15, S21 TX GPIO16, setup button GPIO0 (active low),
green status LED D6 GPIO11 (high = on).

Setup flow with no menus: if WiFi isn't set up, BLE provisioning starts (ESP BLE Provisioning app) and its QR is
printed on the USB console (and shown on the OLED if fitted). Once on WiFi and unpaired, the HomeKit setup QR and code
are shown in an "Add to HomeKit" card at the top of the web page (with an "Open pairing" button once the pairing window
has closed), printed on the console at boot and shown on the OLED. Each device makes up its own setup code and setup ID
on first boot (`HomeKitSetup`, like the thermostat), kept until a factory reset; the page stops giving the code out
once paired. Button: short press wakes the display or reopens an
expired pairing window; hold 5 s = WiFi reset; hold 10 s = factory reset (action happens on release).
Status LED (D6): on while starting; slow blink = WiFi not set up; one blip every 2 s = no WiFi; fast blink = waiting
for HomeKit pairing; two blips = pairing window timed out (short press reopens it); three blips = S21 unit not
replying; off when all is well, with a short flash on each change. Button held: solid = release for WiFi reset,
flicker = release for factory reset. HomeKit identify blinks it fast for 3 s.

## Architecture

### `main/`
- `app_main.cpp` — wires everything: NVS, I2C bus + optional OLED, `HeatPump`, IR or S21 (by the saved connection), room sensor (BME280
  or BMP280 if fitted, else the unit's own over S21, else mock), HAP accessory (CID air conditioner), then starts the heat pump task once every
  listener is added, WiFi, web servers, button, 10 s room poll timer, trend logging, then `hap_start()`.
- `HeatPump` — owns `AcState`, the IR brand and the connection (`Link::Ir` / `Link::S21`, NVS `link`, applies after a
  reboot). `update()` applies a change, notifies listeners and queues a send; a task waits 400 ms for changes to
  settle so a burst of HomeKit writes becomes one command. IR: frames from the original remote update state without
  re-sending. S21: writes D1 (power/mode/set point/fan) and D5 (swing, keeping horizontal swing and humidity from
  the last G5), polls F1 + F5 every 2 s plus one sensor per cycle (RH inside, Ra outside, Re humidity, Rd
  compressor), and adopts the unit's state (source `Unit`) unless a local change is waiting to be sent. FY00/F8 and
  FC are read on connect. State and brand persist in NVS namespace `hpump`.
- `HapHeatPump` — HomeKit Heater Cooler (active, target Auto/Heat/Cool, heating/cooling thresholds, rotation speed in
  steps of 20 = fan auto/1..5, swing) plus a humidity sensor. The Home app shows no fan or swing controls on a Heater
  Cooler, so a linked Fan v2 service repeats them (Active = power, Target fan state = auto/manual, speed 20..100 =
  1..5, swing). A sensor without humidity (BMP280) leaves the humidity service out and adds a temperature sensor service
  last instead (with only the heat pump and its linked fan, the Home app hides the fan: confirmed on 2.2.0, fixed in 2.2.1), with the later IIDs unchanged
  (`addServiceAfter`) and c# raised when that changes between boots. In Auto the set point is the midpoint of the thresholds.
  Dry/Fan modes are web-only. Threshold limits come from the protocol at boot, so a brand change needs a reboot.
  Bump `project(... VERSION ...)` in the top CMakeLists.txt whenever the HomeKit services or characteristics change:
  the SDK only raises the config number (c#) when the firmware version changes, and iOS keeps its cached copy until
  it does.
- `StatusDisplay` — optional OLED: probes 0x3C at boot and does nothing if it doesn't answer. Pages chosen automatically (button hold, messages, WiFi QR, HomeKit QR, status); dims after 60 s.
- `StatusLed` — D6 blink patterns from a state callback (WiFi / pairing / S21 link), button hold and identify
  override it; 20 ms task.
- `ResetButton` — polled GPIO with short press / 5 s / 10 s hold handling.
- `WebBase` (port 8080, `/` redirects to `/control`, `/logs` live device log), `ControlServer` (control page + JSON
  API incl. `/api/pairing`, see its header), `OtaServer` (`/update` firmware upload). One task serves every web client,
  so its wait times are short (3 s; the upload sets 30 s on its own connection). It allows 10 connections: raise
  `CONFIG_LWIP_MAX_SOCKETS` along with it (web + 3, HomeKit 8 + 3, spare). The control page sends one request at a time
  through `request()` (5 s limit), with the polling list in `JOBS`; don't call `fetch` directly.
- `WebLog` — from the thermostat: copies ESP_LOGx and printf output into a 16 KB RAM ring (kept across a crash or
  software restart) for `/logs`; wraps `esp_panic_handler` (`-Wl,--wrap`, main/CMakeLists.txt) to keep the crash
  reason, task and backtrace for the next boot. `weblog::init()` runs first in `app_main`.
- `HomeKitSetup` — per-device random setup code and setup ID in NVS `hksetup`.
- `DeviceName` — the user's name for the device, set on the web page (NVS `storage`/`dev_name`, 40 bytes of UTF-8, empty =
  "IR Heat Pump"). Web page title at once; HomeKit accessory name and DHCP hostname at the next boot. A chosen name is
  used without the SDK's MAC suffix (`UNIQUE_NAME` only for the default). Names set in the Home app never reach the device.
- `ClimateTrend` — room temp/humidity + power/mode/set point every 30 min, 576 entries (~12 days), NVS `ctrend`,
  streamed to the web page in chunks.
- `EventLog` — 256 entries in NVS `hplog`; `ch` holds the change source (system/HomeKit/web/remote/unit). S21
  link lost / back / connection changed are logged too.
- `Timezones` — selectable timezone list, stored in NVS `storage`/`tz_idx`.
- `app_wifi_handler.cpp` — WiFi STA + BLE provisioning (QR), SNTP.

### Components (`components/`)

| Component | Purpose |
|-----------|---------|
| `ir/` | `AcState`, `AcProtocol` interface, `ToshibaProtocol` (72-bit, MSB first, sent twice; swing is a separate 7-byte message), `DaikinProtocol` (ARC 280-bit, LSB first, 3 sections), `IrTransceiver` (RMT TX with carrier, RMT RX split at 12 ms gaps, own transmissions muted). Protocol code is plain C++ and host-tested in `ir/test/`. |
| `s21/` | Daikin S21 serial protocol. `S21Codec` (framing, checksum with control-byte substitution, D1/G1, D5/G5, reversed-decimal sensor values, protocol version) is plain C++ and host-tested in `s21/test/`. `S21Port` drives a UART at 2400 8E2 with RX/TX inversion: send, wait for ACK/NAK (500 ms), read the reply frame and ACK it. Written from the Faikout S21 wiki notes (GPL project: facts only, no code). |
| `sensor/` | `ClimateSensor` interface. `Bme280Sensor` looks for a BME280 or BMP280 (temperature only, humidity NAN) at 0x76 then 0x77 at boot only, measures once a second by itself, and sets the chip up again if it lost power. `Bme280Calc.h` is the datasheet maths, host-tested in `sensor/test/`. `MockClimateSensor` simulates a daily swing that drifts toward the set point while running. |
| `oled/` | `SSD1306I2C` 128×64 OLED driver + fonts. |
| `qrcodegen/` | QR code generation for the WiFi and HomeKit setup screens. |
| `iocfg/` | Pin definitions. |

### HomeKit SDK
`homekit-sdk/` is a git submodule (fork of ESP32 HomeKit SDK). The custom partition table (`partitions_hap.csv`) is required — it adds `sec_cert`, `factory_nvs`, and `nvs_keys` partitions alongside the standard OTA layout.

### Key `sdkconfig.defaults` settings
- `CONFIG_IDF_TARGET="esp32s3"`, console on USB Serial/JTAG (`CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG`)
- `CONFIG_FREERTOS_UNICORE=y` — Single core only (kept from the classic ESP32 build)
- 4 MB flash layout, which fits the N8's 8 MB
- BLE-only (NimBLE stack) for provisioning
- Custom partition table: `partitions_hap.csv`
- HomeKit setup code source via menuconfig (`Kconfig.projbuild`, menu "IR Heat Pump"): made up per device (default),
  fixed `111-22-333` for testing, or factory_nvs; default brand and default connection (IR / S21) also set there

## Code Style

Clang-format with LLVM style, 4-space indentation, 120-character line limit. See `.clang-format`.

## Known Incomplete Areas

- With no BME280 or BMP280 found at boot, IR mode still uses `MockClimateSensor` (so
  HomeKit gets simulated readings, marked "simulated" on the web page) and S21 mode uses the unit's readings (units
  without a humidity sensor may report a fixed 50%)
- S21 driver not yet tested on a real unit. Set points are whole degrees (the unit's 0.5 C steps round up on read),
  Quiet fan reads as auto and a D1 write cancels it, and dry/fan modes send the '@' set point placeholder
- With no OLED, the WiFi provisioning QR is only on the USB console (the HomeKit one is on the web page once on WiFi);
  a headless way to provision WiFi (e.g. a laptop BLE tool) is not built yet
- Schematic ERC has one error: GND_PSU "not driven", because the `mg:PBK-3-5` symbol marks -VO/+VO as plain outputs
  (a PWR_FLAG would then clash); changing those pins to power output in the `mg` library clears it
- Toshiba fan-speed byte mapping and Daikin dry/fan-mode temperatures are from the reference protocol docs and should be
  checked against captures from the real remotes (the web page's "IR receiver" card shows the last frame's bytes)
