# Budget Nursery Monitor

A low-cost nursery room monitor for the **Arduino UNO R3**, built from a standard UNO R3 RFID Learning Kit. It watches temperature, humidity and noise, shows status on LEDs and a 16x2 LCD, and logs CSV over USB.

Quiet-first by design: LEDs and the LCD are the primary alerts. The buzzer is **muted by default**.

## Features

- DHT11 temperature/humidity every 2.5 s, with sensor-error handling (NaN / out-of-range readings never crash the logic).
- Sound sensor with per-bucket debounce and a sustained-noise window, so one thump does not trigger a cry alert.
- Green / yellow / red LEDs: comfortable / warning / alert-or-cry.
- 16x2 LCD with four views, cycled by one button.
- Last alert timestamp and reason, session min/max stats.
- DS1302 RTC, with an automatic software-clock fallback if it is not wired.
- Non-blocking `millis()` timing throughout `loop()`.
- Serial telemetry at 9600 baud.

## Kit parts used

| Part | Qty |
|---|---|
| Arduino UNO R3 + USB cable | 1 |
| Breadboard + jumper wires | 1 set |
| DHT11 temperature/humidity module | 1 |
| LCD1602 (16x2) display | 1 |
| 10 k ohm potentiometer (contrast) | 1 |
| Sound sensor module | 1 |
| DS1302 RTC module + CR2032 | 1 |
| LEDs: green, yellow, red | 1 each |
| 220 ohm resistors | 4 (3 LEDs + LCD backlight) |
| Active buzzer | 1 |
| Pushbutton | 1 |

Wiring: see [docs/wiring.md](docs/wiring.md).

## Required Arduino libraries

Install via **Sketch > Include Library > Manage Libraries...**

| Library Manager name | Author | Needed for |
|---|---|---|
| `DHT sensor library` | Adafruit | DHT11 |
| `Adafruit Unified Sensor` | Adafruit | Dependency of the DHT library |
| `LiquidCrystal` | Arduino (built in) | 16x2 LCD, already bundled with the IDE |
| `LiquidCrystal I2C` | Frank de Brabander | **Optional**, only if `LCD_MODE_I2C` is set |

The DS1302 is driven directly by the sketch, so it needs no library.

CLI equivalent:

```
arduino-cli lib install "DHT sensor library" "Adafruit Unified Sensor"
arduino-cli compile --fqbn arduino:avr:uno nursery_monitor
arduino-cli upload  --fqbn arduino:avr:uno -p <PORT> nursery_monitor
```

## Upload

1. Wire everything per `docs/wiring.md`.
2. Open `nursery_monitor/nursery_monitor.ino` (keep `config.h` beside it).
3. Select **Tools > Board > Arduino AVR Boards > Arduino Uno** and your port.
4. Upload. Open Serial Monitor at **9600 baud** to see telemetry.

The DS1302 is set from the sketch's **compile time** the first time it is detected, so upload soon after compiling. To reset it later, set `RTC_FORCE_SET_ON_BOOT 1`, upload once, then set it back to `0` and upload again.

## Calibration

Everything is in `nursery_monitor/config.h`.

1. **LCD contrast:** turn the 10 k pot until text is clear.
2. **Sound threshold:** press the button until the *Sound* view shows `Lvl` (loudness of the last 100 ms), `Thr` (threshold), `Pk` (session peak) and `Ld` (loud buckets in the window). In the quiet room note the typical `Lvl`; set `SOUND_AMPLITUDE_THRESHOLD` comfortably above it (about 2-3x). Check that talking or crying pushes `Lvl` above `Thr`.
3. **Cry window:** a cry needs `SOUND_SUSTAIN_BUCKETS` loud 100 ms buckets inside `SOUND_WINDOW_MS` (default 15 of 50 = 1.5 s of noise in 5 s). Raise it to reduce false alarms, lower it for more sensitivity. The red LED holds for `SOUND_ALERT_HOLD_MS`.
4. **Comfort bands:** adjust `TEMP_*` and `HUM_*` if your pediatrician recommends different ranges.
5. **Digital sound mode:** set `SOUND_MODE_DIGITAL`, move the wire to `DO` on A0 and set the sensitivity with the module's blue trimmer.

Defaults: ideal 20-24 C and 40-60 % RH (green); 18-20 / 24-26 C and 30-40 / 60-70 % RH (yellow); outside those (red). Readings must move 0.5 C / 2 % back inside a band before a worse level clears.

## Button and LCD guide

| Action | Result |
|---|---|
| Short press | Next view |
| Hold 1 s | Toggle buzzer mute (message shown on LCD) |

| View | Row 1 | Row 2 |
|---|---|---|
| Live | `T:22.5C H:48%` | `14:32:10 OK    M` |
| Last Alert | `Last:Cry/noise` | `14:30:02 2m ago` |
| Min/Max | `Tmin20.1 max23.8` | `Hmin44% max55%` |
| Sound (calibration) | `Lvl 12 Thr 60` | `Pk 240 Ld 0/15` |

On the Live view the last character shows `M` (buzzer muted) or `B` (buzzer will chirp on alerts). `DHT?` replaces the status when the DHT11 stops responding (yellow LED, reason `SENSOR`).

LEDs: green = comfortable, yellow = warning (or sensor error), red = alert (temperature/humidity out of range, or sustained crying/noise).

## Serial output (9600 baud)

Line-oriented CSV with a type prefix.

```
INFO,nursery_monitor,1.0.0,baud=9600,rtc=ds1302
HEADER,time,uptime_s,temp_c,humidity_pct,sound_level,sound_loud_buckets,status,reason,muted,sensor_ok
DATA,14:32:10,3600,22.5,48,12,0,OK,NONE,1,1
EVENT,14:35:42,3792,ALERT,CRY
EVENT,14:36:10,3820,MUTE,0
```

- `DATA` rows arrive every 5 s. `temp_c` and `humidity_pct` are empty when the sensor has failed.
- `status`: `OK`, `WARN`, `ALERT`. `reason`: `NONE`, `CRY`, `TEMP_HIGH`, `TEMP_LOW`, `HUM_HIGH`, `HUM_LOW`, `SENSOR`.
- `EVENT` rows: `ALERT,<reason>` when an alert starts, `MUTE,<1|0>` on mute changes.
- To log on a laptop: `arduino-cli monitor -p <PORT> -c baudrate=9600 >> nursery.log` (`*.log` is git-ignored). Keep only `DATA` rows for a spreadsheet with `grep '^DATA' nursery.log`.

## Compile-time options (`config.h`)

| Option | Default | Alternatives |
|---|---|---|
| `LCD_MODE` | `LCD_MODE_PARALLEL` (4-bit, kit LCD) | `LCD_MODE_I2C` (A4/A5, reserved) |
| `RTC_MODE` | `RTC_MODE_DS1302` (auto-falls back to software clock) | `RTC_MODE_SOFTWARE` |
| `SOUND_MODE` | `SOUND_MODE_ANALOG` | `SOUND_MODE_DIGITAL` |
| `BUZZER_DEFAULT_MUTED` | `true` | `false` |
| `BUZZER_ACTIVE` | `1` | `0` for passive buzzer |

The software clock restarts from the compile time at each power-up, so wire the RTC for real time-keeping across power loss.

## Safety note

This is a hobby project and **not a medical device or certified baby monitor**. Do not rely on it as the only way of watching your baby.

## ESP32 Wi-Fi upgrade path

The code keeps hardware access, thresholds and alert logic in separate sections so it can move to an ESP32 later:

1. Swap the UNO for an ESP32 dev board (3.3 V logic; use an ESP32-safe pin per module and update only the `PIN_*` values in `config.h`; keep the LCD on I2C via `LCD_MODE_I2C`).
2. Keep the `DATA`/`EVENT` line format and send each line over Wi-Fi instead of Serial (MQTT topic or HTTP POST) from `updateTelemetry()` and `printEvent()`.
3. Add push notifications on `EVENT,...,ALERT` (for example via MQTT + a phone app, or ntfy) so alerts reach you without the buzzer.
4. Replace the DS1302 with NTP time; the clock code is isolated in `clockNow()`.
5. Replace the DHT11 with a DHT22/SHT31 for better accuracy using the same `updateDht()` structure.
