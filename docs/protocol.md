# Controller protocol notes

Measured on one VEVOR duct fan controller (MCU STM8S105K6). Other revisions may differ.

## Link

Tuya MCU serial protocol (frames start with `55 AA`), 9600 baud, 8N1, 3.3 V logic, on the pads of the unpopulated Wi-Fi module.
The controller answers a heartbeat (command `00`) and dumps its datapoints on a status query.

| Wi-Fi module pad | MCU pin |
|---|---|
| TXD | 31 (MCU RXD) |
| RXD | 30 (MCU TXD) |
| VCC | 7 (3.3 V) |
| GND | 4 |

## Datapoints

| DP | Type | Meaning |
|---|---|---|
| 2 | enum | mode: 0 ON, 1 OFF, 2 TIMER, 3 AUTO, 4 ALARM SETTING |
| 8 | int | humidity, % |
| 9 | int | temperature, always °F |
| 102 | int | target speed 0-10, shared by ON, AUTO and TIMER |
| 103 | int | current speed 0-10, changes by 1 about every 2.4 s |
| 104 | int | remaining timer time, s; appears only after TIMER has been entered |
| 105 | enum | alarm: 0 none, 8 low humidity (the only one observed) |
| 106 / 108 | int | AUTO: high / low temperature limit |
| 107 / 109 | int | AUTO: high / low humidity limit, % |
| 110 / 112 | int | ALARM: high / low temperature limit |
| 111 / 113 | int | ALARM: high / low humidity limit, % |
| 115 | enum | screen unit: 0 °F, 1 °C |
| 116, 117, 118, 119 | enum | enables of the AUTO limits 106, 107, 108, 109 (119 inferred from the layout) |
| 120, 121, 122, 123 | enum | enables of the ALARM limits 110, 111, 112, 113 |
| 101 | ? | 0 without a fan, 1 with a fan in the tests; probably "fan detected", not confirmed |
| 1, 114, 124, 125, 126 | ? | unknown |

## Things that may surprise you

- **Enables are inverted:** 0 = the limit is active, 1 = disabled.
- **Temperature limits with the screen in °C:** DP 106, 108, 110 and 112 are reported 18 °F too high, and a write is expected the same way (°F + 18). The write rule was measured on DP 106 only.
- **A triggered alarm** drives the fan to speed 10 without changing DP 2 or DP 102. Only the low-humidity alarm was observed.
- **Settings survive power loss,** including the target speed.
- **DP 2 stays at TIMER** after the timer runs out.
