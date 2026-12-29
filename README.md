# VEVOR duct fan controller in Home Assistant

Polish version: [README.pl.md](README.pl.md)

An ESP8266 module running ESPHome sits in place of the unpopulated Wi-Fi module on the VEVOR duct fan controller and talks to the controller's MCU over UART (Tuya MCU protocol, 9600 8N1).

<p align="center">
  <img src="docs/images/module-on-pcb.jpg" alt="ESP8266 module soldered onto the controller board" width="62%">
  <img src="docs/images/home-assistant.png" alt="Device page in Home Assistant" width="35%">
</p>

## What it does

- **Normal operation:** the controller runs its own automation; Home Assistant (HA) shows the state and changes the settings.
- **Takeover (“HA control” switch):** HA sets the fan speed directly, e.g. from a CO2 sensor. A takeover starts from the current speed (from the target speed during an alarm), so turn control on first, then set the speed. A mode or speed change on the panel is reverted after about 5 s. Turning the switch off restores the previous speed and mode.
- **HA lost:** after 5 minutes without HA the takeover ends and the previous settings are restored (see [Limitations](#limitations)).
- **Alarm:** a triggered alarm (only the low-humidity alarm was observed) spins the fan up to 10 and wins over the takeover. This was measured over serial before installation, not during a takeover by the ESP.
- **Choosing another mode in HA** (anything but ON) during a takeover ends it: the saved speed is restored and the chosen mode is set.

## WARNING: never run `stm8flash -u` or `stm8flash -w`

The controller's MCU (STM8S105K6) is read-protected. **Lifting the protection erases the factory firmware, and there is no copy of it.** The controller would be dead for good. The ESP does not need anything from the SWIM port.

## Hardware connection

Unplug the controller from mains before soldering or rewiring anything.

The module goes onto the empty Wi-Fi module pads. Check every pad with an ohmmeter before soldering; module variants differ. On the measured board:

| Module pad | Controller |
|---|---|
| TXD0 (GPIO1) | MCU pin 31 (RXD) |
| RXD0 (GPIO3) | MCU pin 30 (TXD) |
| VCC | MCU pin 7 (3.3 V) |
| GND | MCU pin 4 (GND) |

**The PCB routes only VCC, GND, RXD and TXD**, so the boot pull resistors have to be on the module itself (recommended value 10 kΩ):

| Resistor | Need |
|---|---|
| EN to 3V3 | required |
| GPIO15 to GND | required |
| GPIO0 to 3V3 | recommended |
| GPIO2 to 3V3 | recommended |

In the built unit only the resistors on EN and GPIO15 are soldered, and they proved sufficient. On the bench a 10 kΩ pull-up on GPIO2 was also used.

Nothing else may drive the UART lines: remove any USB-UART converter from them before fitting the module.

A 220 uF / 35 V capacitor was added on the supply. The 3.3 V rail was not measured with the module installed.

## First flash

Flash the module **before soldering it in**, powered from a 3.3 V supply that gives at least 500 mA, **not from the USB converter's regulator**. Use one 3.3 V source at a time: with the external supply, leave the converter's 3.3 V pin unconnected, and never power a module that is soldered into a powered controller from a second source.

Wiring for flashing:

| Module | Connect to |
|---|---|
| TXD0 (GPIO1) | converter RX |
| RXD0 (GPIO3) | converter TX |
| GND | converter GND and supply GND |
| VCC | supply 3.3 V |
| EN | 3V3 |
| GPIO15 | GND |
| GPIO0 | GND (enters the bootloader) |
| GPIO2 | 3V3 through 10 kΩ (used on the bench) |

The USB converter must use 3.3 V logic.

```sh
cp secrets.example.yaml secrets.yaml   # then fill in your own values
./esphome.sh compile vevor-fan.yaml
uvx esptool --port /dev/ttyUSB0 write_flash 0x0 .esphome/build/vevor-fan/.pioenvs/vevor-fan/firmware.bin
```

Then disconnect GPIO0 from GND, restart, check that the device appears in HA and **verify one OTA update before soldering**.

The build assumes 1 MB of flash (`esp01_1m`). With 1 MB the image has to stay below 500,000 bytes, otherwise OTA does not fit.

## Updates over OTA

```sh
./esphome.sh run vevor-fan.yaml --device <device address>
./esphome.sh logs vevor-fan.yaml --device <device address>
```

`esphome.sh` runs a pinned ESPHome version in Docker.

Turn “HA control” off before an OTA update that changes the configuration: the saved takeover state may be lost.

## Entities

| Entity | Type | Notes |
|---|---|---|
| Mode | select | ON, OFF, TIMER, AUTO, ALARM SETTING |
| Target speed | number | 0-10 |
| Current speed | sensor | 0-10 |
| Temperature | sensor | °C |
| Humidity | sensor | % |
| Time remaining | sensor | s; unknown until TIMER has been entered |
| AUTO temperature high limit, AUTO temperature low limit, ALARM temperature high limit, ALARM temperature low limit | number | °C, -9 to 90 |
| AUTO humidity high limit, AUTO humidity low limit, ALARM humidity high limit, ALARM humidity low limit | number | %, 0 to 100 |
| AUTO/ALARM temperature/humidity high/low limit enabled | switch | 8 switches |
| Alarm active | binary sensor | DP 105 ≠ 0; only the low-humidity alarm was observed |
| HA control | switch | takeover |
| Takeover end reason | text sensor | `HA`, `connection lost`, `-` |
| Panel mode change | event (`changed`) | mode changed on the panel outside a takeover |
| Unknown DP 1, 101, 114, 124, 125, 126 | sensor | diagnostic, disabled by default |

## HA blueprints

Copy the files to `blueprints/automation/` in the HA configuration and create automations from them. **They have not been tested on HA.**

- [`ha/vevor_co2.yaml`](ha/vevor_co2.yaml): CO2 ventilation. Starts the takeover at 800 ppm and raises the speed linearly from 2 to 10 up to 1400 ppm. Turns it off below the low threshold minus the hysteresis (750 ppm by default), or when the sensor is unavailable for 10 minutes. Because of the 1-minute trigger and the 2-minute pause, speed changes are in practice about 3 minutes apart. To control the fan by hand, disable the automation, then turn off “HA control”.
- [`ha/vevor_panel.yaml`](ha/vevor_panel.yaml): notification when the mode is changed on the panel.

## Limitations

- **Abrupt HA loss** (power cut, network failure): the API keepalive needs about 150 s to notice, so restoring can start about 450 s after the loss. The 300 s figure holds for a graceful disconnect. The abrupt case was not tested.
- **Any API client that subscribes to states counts as HA.** `esphome logs` must run with states off, as `esphome.sh` sets it (`ESPHOME_LOG_STATES=false`); outside it use `logs --no-states`. A log window in the ESPHome dashboard may also count as HA.
- **The 5-minute return covers only loss of the HA connection,** not a disabled, deleted or failing automation: the takeover then stays at the last speed.
- **The CO2 blueprint also turns off a manually started takeover** when CO2 is below its off threshold (750 ppm by default).
- **Not exercised on the device:** HA writes of temperature limits, humidity limits and limit enables (only DP 106 and 113 were written, over serial), and a takeover from TIMER.
- **If the ESP dies for good during a takeover,** the fan stays at the last speed in ON mode. During a takeover the panel cannot stop the fan permanently: turn off “HA control” or the power.
- **An alarm overrides the speed** set by HA. Only the low-humidity alarm was observed, in ON mode, not in AUTO; it was measured over serial before installation, not during a takeover by the ESP.
- **OUT1 and OUT2 follow the same speed.** They are probably parallel outputs; this was not measured.
- **Temperature limits in HA are -9 to 90 °C,** while the panel in °C allows up to 100.
- The controller reports temperature limits 18 °F too high when its screen is in °C. The ESP corrects this; the write rule was measured on the AUTO high limit only.
- **Logs are available over Wi-Fi only:** UART0 belongs to the controller.

## Tested on the device

Takeover and restore from ON, AUTO and OFF, panel changes being reverted, loss of the HA connection (restore after 300 s) and an ESP restart during a takeover. The blueprints and writing limits from HA were not tested.

## More

- [Controller protocol and datapoint map](docs/protocol.md)
- Host tests of the takeover logic: `bash tests/run.sh`

## Disclaimer

This is a modification of a mains-powered device and it voids the warranty. Do it at your own risk and only with the mains unplugged.

## License

[MIT](LICENSE)
