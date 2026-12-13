// Budget Nursery Monitor - central configuration.
// Target: Arduino UNO R3 (arduino:avr:uno). Pin map must match docs/wiring.md.
#ifndef NURSERY_CONFIG_H
#define NURSERY_CONFIG_H

#define FIRMWARE_VERSION "1.0.0"
#define SERIAL_BAUD 9600

// ---------------------------------------------------------------------------
// Compile-time options
// ---------------------------------------------------------------------------

// LCD wiring: kit-standard 4-bit parallel LiquidCrystal (default), or an
// optional I2C backpack (needs the "LiquidCrystal I2C" library; uses A4/A5,
// which are kept free in the pin map for exactly this reason).
#define LCD_MODE_PARALLEL 0
#define LCD_MODE_I2C 1
#define LCD_MODE LCD_MODE_PARALLEL
#define LCD_I2C_ADDR 0x27

// Clock source. DS1302 is auto-detected at boot; if it is missing or not wired
// yet, the sketch silently falls back to a millis()-based software clock
// seeded from the compile time. RTC_MODE_SOFTWARE skips the DS1302 entirely.
#define RTC_MODE_SOFTWARE 0
#define RTC_MODE_DS1302 1
#define RTC_MODE RTC_MODE_DS1302
#define RTC_FORCE_SET_ON_BOOT 0  // 1 = rewrite DS1302 from compile time at boot

// Sound sensor module output used on SOUND_PIN:
//   ANALOG  - AO pin, amplitude based (recommended, calibratable in software)
//   DIGITAL - DO pin, trigger level set with the module's blue trimmer
#define SOUND_MODE_ANALOG 0
#define SOUND_MODE_DIGITAL 1
#define SOUND_MODE SOUND_MODE_ANALOG

// Quiet-first nursery mode: the buzzer stays silent until it is unmuted with a
// long button press. LEDs and the LCD remain the primary alerts.
#define BUZZER_DEFAULT_MUTED true
#define BUZZER_ACTIVE 1          // 1 = active buzzer (on/off), 0 = passive (tone())
#define BUZZER_TONE_HZ 2000      // passive buzzer only

// ---------------------------------------------------------------------------
// Pin assignments (D0/D1 reserved for USB Serial; A4/A5 reserved for I2C)
// ---------------------------------------------------------------------------
#define PIN_DHT 2          // DHT11 signal
#define PIN_BUTTON 3       // pushbutton to GND (INPUT_PULLUP)
#define PIN_RTC_RST 4      // DS1302 RST / CE
#define PIN_RTC_DAT 5      // DS1302 DAT / I/O
#define PIN_RTC_CLK 6      // DS1302 CLK / SCLK
#define PIN_LCD_RS 7
#define PIN_LCD_EN 8
#define PIN_LCD_D4 9
#define PIN_LCD_D5 10
#define PIN_LCD_D6 11
#define PIN_LCD_D7 12
#define PIN_BUZZER 13
#define PIN_SOUND A0       // sound module AO (analog mode) or DO (digital mode)
#define PIN_LED_GREEN A1
#define PIN_LED_YELLOW A2
#define PIN_LED_RED A3

// ---------------------------------------------------------------------------
// Comfort thresholds
// ---------------------------------------------------------------------------
// Ideal band is green. Outside ideal but inside the warning band is yellow.
// Outside the warning band is red (alert).
#define TEMP_IDEAL_MIN_C 20.0f
#define TEMP_IDEAL_MAX_C 24.0f
#define TEMP_WARN_MIN_C 18.0f
#define TEMP_WARN_MAX_C 26.0f

#define HUM_IDEAL_MIN_PCT 40.0f
#define HUM_IDEAL_MAX_PCT 60.0f
#define HUM_WARN_MIN_PCT 30.0f
#define HUM_WARN_MAX_PCT 70.0f

// A worse level only clears once the reading is this far back inside the band
// (prevents LED flicker around a threshold).
#define TEMP_HYSTERESIS_C 0.5f
#define HUM_HYSTERESIS_PCT 2.0f

// ---------------------------------------------------------------------------
// DHT11 sampling
// ---------------------------------------------------------------------------
#define DHT_READ_INTERVAL_MS 2500UL   // DHT11 needs >= 2000 ms between reads
#define DHT_FAIL_LIMIT 3              // consecutive failures before "sensor error"
#define DHT_TEMP_VALID_MIN_C 0.0f     // DHT11 spec range with margin
#define DHT_TEMP_VALID_MAX_C 60.0f
#define DHT_HUM_VALID_MIN_PCT 0.0f
#define DHT_HUM_VALID_MAX_PCT 100.0f

// ---------------------------------------------------------------------------
// Sound / cry detection
// ---------------------------------------------------------------------------
// Samples are grouped into short buckets. A bucket is "loud" when its
// peak-to-peak amplitude (analog) or trigger count (digital) passes the
// threshold, so one thump marks a single bucket at most. A cry is flagged only
// when enough loud buckets accumulate inside the sliding window.
#define SOUND_BUCKET_MS 100UL
#define SOUND_WINDOW_MS 5000UL           // sliding window length
#define SOUND_SUSTAIN_BUCKETS 15         // loud buckets needed in the window (~1.5 s)
#define SOUND_AMPLITUDE_THRESHOLD 60     // analog: peak-to-peak counts (0-1023)
#define SOUND_DIGITAL_ACTIVE_LEVEL HIGH  // digital: DO level when sound detected
#define SOUND_DIGITAL_MIN_HITS 2         // digital: active samples per loud bucket
#define SOUND_ALERT_HOLD_MS 15000UL      // keep red LED on this long after the last trigger
#define SOUND_STARTUP_IGNORE_MS 3000UL   // ignore sensor settling noise after boot

// ---------------------------------------------------------------------------
// Button
// ---------------------------------------------------------------------------
#define BUTTON_DEBOUNCE_MS 30UL
#define BUTTON_LONG_PRESS_MS 1000UL      // hold to toggle buzzer mute

// ---------------------------------------------------------------------------
// Buzzer (only audible when unmuted, and only for alerts)
// ---------------------------------------------------------------------------
#define BUZZER_CHIRPS 2
#define BUZZER_CHIRP_MS 120UL
#define BUZZER_GAP_MS 120UL
#define BUZZER_REPEAT_MS 20000UL         // repeat chirps while an alert persists

// ---------------------------------------------------------------------------
// Display and telemetry timing
// ---------------------------------------------------------------------------
#define LCD_REFRESH_MS 500UL
#define LCD_FLASH_MS 1500UL              // duration of transient messages (mute toggle)
#define TELEMETRY_INTERVAL_MS 5000UL

#endif
