# Wiring Guide - Arduino UNO R3

All pins below match `nursery_monitor/config.h`. Wire with the UNO **unpowered** (USB unplugged).

## Pin map (no conflicts)

| UNO pin | Config name | Connects to | Notes |
|---|---|---|---|
| D0 (RX) | - | *reserved* | USB Serial - leave free |
| D1 (TX) | - | *reserved* | USB Serial - leave free |
| D2 | `PIN_DHT` | DHT11 `S`/`DATA` | |
| D3 | `PIN_BUTTON` | Pushbutton leg A | Other leg to GND, `INPUT_PULLUP` (no resistor) |
| D4 | `PIN_RTC_RST` | DS1302 `RST` (CE) | |
| D5 | `PIN_RTC_DAT` | DS1302 `DAT` (I/O) | |
| D6 | `PIN_RTC_CLK` | DS1302 `CLK` (SCLK) | |
| D7 | `PIN_LCD_RS` | LCD pin 4 `RS` | |
| D8 | `PIN_LCD_EN` | LCD pin 6 `E` | |
| D9 | `PIN_LCD_D4` | LCD pin 11 `D4` | |
| D10 | `PIN_LCD_D5` | LCD pin 12 `D5` | |
| D11 | `PIN_LCD_D6` | LCD pin 13 `D6` | |
| D12 | `PIN_LCD_D7` | LCD pin 14 `D7` | |
| D13 | `PIN_BUZZER` | Buzzer `+` | Onboard LED blinks with it - normal |
| A0 | `PIN_SOUND` | Sound module `AO` | Or `DO` if `SOUND_MODE_DIGITAL`; never both |
| A1 | `PIN_LED_GREEN` | 220 ohm -> green LED anode | |
| A2 | `PIN_LED_YELLOW` | 220 ohm -> yellow LED anode | |
| A3 | `PIN_LED_RED` | 220 ohm -> red LED anode | |
| A4 | - | *reserved (I2C SDA)* | Free for optional I2C LCD (`LCD_MODE_I2C`) |
| A5 | - | *reserved (I2C SCL)* | Free for optional I2C LCD |
| 5V | - | Power rail `+` | |
| GND | - | Power rail `-` | Any GND pin |

## Module details

### DHT11 (temperature / humidity)
| Module pin | Connect to |
|---|---|
| `S` / `DATA` | D2 |
| `VCC` / middle or `+` | 5V rail |
| `GND` / `-` | GND rail |

A 3-pin kit module already has the pull-up resistor. A bare 4-pin DHT11 needs 10 k ohm between `VCC` and `DATA`; leave pin 3 (NC) open.

### 16x2 LCD (1602, 4-bit parallel) + 10 k ohm contrast pot
| LCD pin | Name | Connect to |
|---|---|---|
| 1 | VSS | GND rail |
| 2 | VDD | 5V rail |
| 3 | V0 | 10 k pot **middle** pin (wiper) |
| 4 | RS | D7 |
| 5 | RW | GND rail |
| 6 | E | D8 |
| 7-10 | D0-D3 | not connected |
| 11 | D4 | D9 |
| 12 | D5 | D10 |
| 13 | D6 | D11 |
| 14 | D7 | D12 |
| 15 | A (backlight +) | 5V rail via 220 ohm |
| 16 | K (backlight -) | GND rail |

Pot outer pins: one to 5V, one to GND. If the screen shows nothing or solid blocks, turn the pot slowly until text appears.

### Sound sensor module
| Module pin | Connect to |
|---|---|
| `AO` | A0 (default analog mode) |
| `DO` | leave open (or A0 instead of AO for digital mode) |
| `+` / `VCC` | 5V rail |
| `G` / `GND` | GND rail |

### RTC module (DS1302)
| Module pin | Connect to |
|---|---|
| `VCC` | 5V rail |
| `GND` | GND rail |
| `CLK` | D6 |
| `DAT` | D5 |
| `RST` | D4 |

Fit the CR2032 coin cell so time survives power loss. The sketch works without the RTC wired: it falls back to a software clock automatically.

### Status LEDs (each with a 220 ohm resistor)
| LED | Path |
|---|---|
| Green | A1 -> 220 ohm -> LED long leg (anode); short leg (cathode) -> GND |
| Yellow | A2 -> 220 ohm -> LED long leg (anode); short leg (cathode) -> GND |
| Red | A3 -> 220 ohm -> LED long leg (anode); short leg (cathode) -> GND |

### Buzzer
| Buzzer pin | Connect to |
|---|---|
| `+` (long leg / marked) | D13 |
| `-` | GND rail |

Use the **active** buzzer (sealed bottom, beeps when powered) for the default `BUZZER_ACTIVE 1`. For the passive one, set `BUZZER_ACTIVE 0`. It stays silent until unmuted by a long button press.

### Pushbutton
| Leg | Connect to |
|---|---|
| One side | D3 |
| Opposite side | GND rail |

## Breadboard power-rail tips

- Jumper UNO `5V` to one rail (`+`) and `GND` to the other (`-`). Every module's ground must share this common GND.
- On full-length breadboards the rails are often split in the middle; bridge the gap with a jumper or the far-half modules will have no power.
- Mind polarity: reversed 5V/GND can destroy the DHT11 or RTC.
- Group modules by power: LCD + backlight draw the most (~20-30 mA). Keep wires short for the sound sensor to reduce analog noise.
- Optional: a 100 nF capacitor across the rails near the DHT11 smooths noisy readings.
- Do not wire anything to D0/D1; they interfere with USB uploads.

## Power: USB vs 9V battery

| Source | How | Notes |
|---|---|---|
| USB (recommended) | USB-B cable to a 5V wall adapter or laptop | Stable 5V, also gives Serial logging. Best for an unattended nursery. |
| 9V battery | Snap-on battery clip into the barrel jack (centre positive) | Total draw is ~50-80 mA, so an alkaline 9V lasts only a few hours (the on-board regulator wastes the excess as heat). Fine for testing, not overnight. |

Do not feed 5V into both the USB port and the `5V` pin at once. Keep power cables and the battery out of the baby's reach.
