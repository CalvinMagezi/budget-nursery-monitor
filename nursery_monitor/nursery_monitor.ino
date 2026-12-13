// Budget Nursery Monitor - Arduino UNO R3 (arduino:avr:uno)
//
// Non-blocking, millis()-based monitor for a nursery room:
//   DHT11 temp/humidity, sound (cry) sensor, 16x2 LCD, status LEDs,
//   optional buzzer (muted by default), DS1302 RTC with software-clock
//   fallback, and CSV/key-value telemetry over USB Serial.
//
// All pins, thresholds and options live in config.h. Wiring: docs/wiring.md.

#include <DHT.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "config.h"

#if LCD_MODE == LCD_MODE_I2C
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#else
#include <LiquidCrystal.h>
#endif

// ---------------------------------------------------------------------------
// Compile-time sanity checks
// ---------------------------------------------------------------------------
#if DHT_READ_INTERVAL_MS < 2000UL
#error "DHT11 must not be read more often than every 2000 ms"
#endif
#if (SOUND_WINDOW_MS % SOUND_BUCKET_MS) != 0 || (SOUND_WINDOW_MS / SOUND_BUCKET_MS) > 255
#error "SOUND_WINDOW_MS must be a multiple of SOUND_BUCKET_MS with at most 255 buckets"
#endif

#define SOUND_BUCKETS ((uint8_t)(SOUND_WINDOW_MS / SOUND_BUCKET_MS))
#if SOUND_MODE == SOUND_MODE_ANALOG
#define SOUND_LEVEL_THRESHOLD SOUND_AMPLITUDE_THRESHOLD
#else
#define SOUND_LEVEL_THRESHOLD SOUND_DIGITAL_MIN_HITS
#endif

// ---------------------------------------------------------------------------
// Types
// ---------------------------------------------------------------------------
enum Level : uint8_t { LEVEL_OK, LEVEL_WARN, LEVEL_ALERT };
enum Reason : uint8_t {
  REASON_NONE,
  REASON_CRY,
  REASON_TEMP_HIGH,
  REASON_TEMP_LOW,
  REASON_HUM_HIGH,
  REASON_HUM_LOW,
  REASON_SENSOR,
  REASON_COUNT
};
enum View : uint8_t { VIEW_LIVE, VIEW_LAST_ALERT, VIEW_STATS, VIEW_SOUND, VIEW_COUNT };

struct Stamp {
  uint8_t h, m, s;
};

static const char *const REASON_CODE[REASON_COUNT] = {
    "NONE", "CRY", "TEMP_HIGH", "TEMP_LOW", "HUM_HIGH", "HUM_LOW", "SENSOR"};
static const char *const REASON_LABEL[REASON_COUNT] = {
    "None", "Cry/noise", "Temp high", "Temp low", "Humid high", "Humid low", "Sensor err"};
static const char *const LEVEL_TEXT[3] = {"OK", "WARN", "ALERT"};

// ---------------------------------------------------------------------------
// Globals
// ---------------------------------------------------------------------------
#if LCD_MODE == LCD_MODE_I2C
static LiquidCrystal_I2C lcd(LCD_I2C_ADDR, 16, 2);
#else
static LiquidCrystal lcd(PIN_LCD_RS, PIN_LCD_EN, PIN_LCD_D4, PIN_LCD_D5, PIN_LCD_D6, PIN_LCD_D7);
#endif

static DHT dht(PIN_DHT, DHT11);

// Environment
static float tempC = NAN, humPct = NAN;
static float tempMin = NAN, tempMax = NAN, humMin = NAN, humMax = NAN;
static uint8_t dhtFails = 0;
static bool dhtOk = true;
static uint32_t lastDhtMs = 0;
static Level tempLevel = LEVEL_OK, humLevel = LEVEL_OK;

// Sound
static uint16_t sbMin = 1023, sbMax = 0, sbHits = 0;
static uint32_t sbStartMs = 0, lastSampleMs = 0;
static uint8_t soundRing[SOUND_BUCKETS];
static uint8_t soundRingIdx = 0, soundLoudCount = 0;
static uint16_t soundLastLevel = 0, soundPeakLevel = 0;
static bool soundAlertActive = false;
static uint32_t soundAlertUntilMs = 0;

// Status and alerts
static Level statusLevel = LEVEL_OK;
static Reason statusReason = REASON_NONE;
static Reason lastAlertReason = REASON_NONE;
static Stamp lastAlertStamp = {0, 0, 0};
static uint32_t lastAlertMs = 0;
static uint16_t alertCount = 0;

// Clock
static bool rtcPresent = false;
static uint32_t softBaseSec = 0;

// Button / mute / buzzer
static bool muted = BUZZER_DEFAULT_MUTED;
static bool btnRaw = false, btnStable = false, btnLongFired = false;
static uint32_t btnChangeMs = 0, btnPressedMs = 0;
static bool buzzArmed = false, buzzOn = false;
static uint8_t chirpsLeft = 0;
static uint32_t buzzToggleMs = 0, buzzRepeatMs = 0;

// Display
static View currentView = VIEW_LIVE;
static uint32_t lcdNextMs = 0, flashUntilMs = 0, telemetryNextMs = 0;
static char flashLine0[17], flashLine1[17];
static bool flashActive = false;

static inline bool due(uint32_t now, uint32_t since, uint32_t interval) {
  return (uint32_t)(now - since) >= interval;
}

// ---------------------------------------------------------------------------
// Clock: DS1302 (bit-banged, no library) with software fallback
// ---------------------------------------------------------------------------
static uint8_t toBcd(uint8_t v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }
static uint8_t fromBcd(uint8_t v) { return (uint8_t)((v >> 4) * 10 + (v & 0x0F)); }

static bool bcdValid(uint8_t v) { return (v >> 4) <= 9 && (v & 0x0F) <= 9; }

static void rtcStart() {
  digitalWrite(PIN_RTC_CLK, LOW);
  digitalWrite(PIN_RTC_RST, HIGH);
  delayMicroseconds(4);
}

static void rtcStop() {
  digitalWrite(PIN_RTC_RST, LOW);
  pinMode(PIN_RTC_DAT, INPUT);
  delayMicroseconds(4);
}

// Shifts a byte out LSB first. If releaseAfter is set, DAT becomes an input
// right after the last falling edge because the DS1302 then drives the line.
static void rtcShiftOut(uint8_t v, bool releaseAfter) {
  pinMode(PIN_RTC_DAT, OUTPUT);
  for (uint8_t i = 0; i < 8; i++) {
    digitalWrite(PIN_RTC_DAT, v & 1);
    v >>= 1;
    delayMicroseconds(2);
    digitalWrite(PIN_RTC_CLK, HIGH);
    delayMicroseconds(2);
    digitalWrite(PIN_RTC_CLK, LOW);
    if (releaseAfter && i == 7) pinMode(PIN_RTC_DAT, INPUT);
    delayMicroseconds(2);
  }
}

static uint8_t rtcShiftIn() {
  uint8_t v = 0;
  for (uint8_t i = 0; i < 8; i++) {
    if (digitalRead(PIN_RTC_DAT)) v |= (uint8_t)(1 << i);
    digitalWrite(PIN_RTC_CLK, HIGH);
    delayMicroseconds(2);
    digitalWrite(PIN_RTC_CLK, LOW);
    delayMicroseconds(2);
  }
  return v;
}

// Burst layout: sec, min, hour, date, month, weekday, year, write-protect.
static void rtcReadBurst(uint8_t buf[8]) {
  rtcStart();
  rtcShiftOut(0xBF, true);
  for (uint8_t i = 0; i < 8; i++) buf[i] = rtcShiftIn();
  rtcStop();
}

static void rtcWriteBurst(const uint8_t buf[8]) {
  rtcStart();
  rtcShiftOut(0xBE, false);
  for (uint8_t i = 0; i < 8; i++) rtcShiftOut(buf[i], false);
  rtcStop();
}

static void rtcClearWriteProtect() {
  rtcStart();
  rtcShiftOut(0x8E, false);
  rtcShiftOut(0x00, false);
  rtcStop();
}

// A floating (unwired) bus yields all-ones/zeros or random bytes, which fail
// these range checks, so this doubles as presence detection.
static bool rtcDecode(const uint8_t b[8], Stamp &out) {
  if (b[0] & 0x80) return false;  // clock-halt bit set
  if (b[2] & 0x80) return false;  // 12 h mode, not used here
  for (uint8_t i = 0; i < 7; i++) {
    if (!bcdValid(b[i] & (i == 0 ? 0x7F : (i == 2 ? 0x3F : 0xFF)))) return false;
  }
  uint8_t s = fromBcd(b[0] & 0x7F), m = fromBcd(b[1]), h = fromBcd(b[2] & 0x3F);
  uint8_t date = fromBcd(b[3]), month = fromBcd(b[4]), wday = fromBcd(b[5]);
  if (s > 59 || m > 59 || h > 23) return false;
  if (date < 1 || date > 31 || month < 1 || month > 12 || wday < 1 || wday > 7) return false;
  out.h = h;
  out.m = m;
  out.s = s;
  return true;
}

static uint32_t compileTimeSeconds() {
  const char *t = __TIME__;  // "HH:MM:SS"
  return (uint32_t)((t[0] - '0') * 10 + (t[1] - '0')) * 3600UL +
         (uint32_t)((t[3] - '0') * 10 + (t[4] - '0')) * 60UL +
         (uint32_t)((t[6] - '0') * 10 + (t[7] - '0'));
}

static void rtcWriteCompileTime() {
  static const char MONTHS[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
  const char *d = __DATE__;  // "Mmm dd yyyy"
  uint8_t month = 1;
  for (uint8_t i = 0; i < 12; i++) {
    if (strncmp(d, MONTHS + i * 3, 3) == 0) month = (uint8_t)(i + 1);
  }
  uint8_t date = (uint8_t)((d[4] == ' ' ? 0 : d[4] - '0') * 10 + (d[5] - '0'));
  uint8_t year = (uint8_t)((d[9] - '0') * 10 + (d[10] - '0'));
  uint32_t sec = compileTimeSeconds();

  uint8_t b[8] = {toBcd(sec % 60), toBcd((sec / 60) % 60), toBcd(sec / 3600), toBcd(date),
                  toBcd(month),    1 /* weekday unused */, toBcd(year),       0};
  rtcClearWriteProtect();
  rtcWriteBurst(b);
}

static bool rtcInit() {
#if RTC_MODE == RTC_MODE_DS1302
  pinMode(PIN_RTC_RST, OUTPUT);
  pinMode(PIN_RTC_CLK, OUTPUT);
  pinMode(PIN_RTC_DAT, INPUT);
  digitalWrite(PIN_RTC_RST, LOW);
  digitalWrite(PIN_RTC_CLK, LOW);

  uint8_t b[8];
  Stamp s;
  if (!RTC_FORCE_SET_ON_BOOT) {
    rtcReadBurst(b);
    if (rtcDecode(b, s)) return true;
  }
  // Fresh/halted chip: seed it from compile time and confirm it took.
  rtcWriteCompileTime();
  rtcReadBurst(b);
  return rtcDecode(b, s);
#else
  return false;
#endif
}

static Stamp clockNow() {
  Stamp s;
  uint32_t uptimeSec = millis() / 1000UL;
  if (rtcPresent) {
    uint8_t b[8];
    rtcReadBurst(b);
    if (rtcDecode(b, s)) {
      // Keep the software clock in step so it can take over seamlessly.
      uint32_t rtcSec = (uint32_t)s.h * 3600UL + (uint32_t)s.m * 60UL + s.s;
      softBaseSec = (rtcSec + 86400UL - (uptimeSec % 86400UL)) % 86400UL;
      return s;
    }
  }
  uint32_t sec = (softBaseSec + uptimeSec) % 86400UL;
  s.h = (uint8_t)(sec / 3600UL);
  s.m = (uint8_t)((sec / 60UL) % 60UL);
  s.s = (uint8_t)(sec % 60UL);
  return s;
}

static void fmtStamp(char *out, size_t n, const Stamp &t) {
  snprintf(out, n, "%02u:%02u:%02u", (unsigned)t.h, (unsigned)t.m, (unsigned)t.s);
}

// ---------------------------------------------------------------------------
// Formatting helpers
// ---------------------------------------------------------------------------
static void fmtFloat(char *out, size_t n, float v, uint8_t decimals) {
  if (isnan(v)) {
    strncpy(out, "--", n);
    out[n - 1] = '\0';
    return;
  }
  char tmp[10];
  dtostrf(v, 1, decimals, tmp);
  strncpy(out, tmp, n);
  out[n - 1] = '\0';
}

static void fmtPct(char *out, size_t n, float v) {
  if (isnan(v)) {
    strncpy(out, "--", n);
    out[n - 1] = '\0';
  } else {
    snprintf(out, n, "%d", (int)lroundf(v));
  }
}

// ---------------------------------------------------------------------------
// Environment (DHT11)
// ---------------------------------------------------------------------------
static Level classify(float v, float idealLo, float idealHi, float warnLo, float warnHi) {
  if (v < warnLo || v > warnHi) return LEVEL_ALERT;
  if (v < idealLo || v > idealHi) return LEVEL_WARN;
  return LEVEL_OK;
}

// A worse previous level only clears once the value is `hyst` inside the band.
static Level classifyHyst(float v, float idealLo, float idealHi, float warnLo, float warnHi,
                          float hyst, Level prev) {
  Level raw = classify(v, idealLo, idealHi, warnLo, warnHi);
  if (prev > raw) {
    Level tight = classify(v, idealLo + hyst, idealHi - hyst, warnLo + hyst, warnHi - hyst);
    return tight < prev ? tight : prev;
  }
  return raw;
}

static void trackMinMax(float v, float &lo, float &hi) {
  if (isnan(lo) || v < lo) lo = v;
  if (isnan(hi) || v > hi) hi = v;
}

static void updateDht(uint32_t now) {
  if (!due(now, lastDhtMs, DHT_READ_INTERVAL_MS)) return;
  lastDhtMs = now;

  float h = dht.readHumidity();
  float t = dht.readTemperature();
  bool valid = !isnan(h) && !isnan(t) && t >= DHT_TEMP_VALID_MIN_C && t <= DHT_TEMP_VALID_MAX_C &&
               h >= DHT_HUM_VALID_MIN_PCT && h <= DHT_HUM_VALID_MAX_PCT;

  if (valid) {
    dhtFails = 0;
    dhtOk = true;
    tempC = t;
    humPct = h;
    trackMinMax(t, tempMin, tempMax);
    trackMinMax(h, humMin, humMax);
    tempLevel = classifyHyst(t, TEMP_IDEAL_MIN_C, TEMP_IDEAL_MAX_C, TEMP_WARN_MIN_C,
                             TEMP_WARN_MAX_C, TEMP_HYSTERESIS_C, tempLevel);
    humLevel = classifyHyst(h, HUM_IDEAL_MIN_PCT, HUM_IDEAL_MAX_PCT, HUM_WARN_MIN_PCT,
                            HUM_WARN_MAX_PCT, HUM_HYSTERESIS_PCT, humLevel);
    return;
  }

  // Keep the last good reading through brief glitches; flag an error if it persists.
  if (dhtFails < 255) dhtFails++;
  if (dhtFails >= DHT_FAIL_LIMIT) {
    dhtOk = false;
    tempC = NAN;
    humPct = NAN;
    tempLevel = LEVEL_OK;
    humLevel = LEVEL_OK;
  }
}

// ---------------------------------------------------------------------------
// Sound / cry detection
// ---------------------------------------------------------------------------
static void closeSoundBucket(uint32_t now) {
#if SOUND_MODE == SOUND_MODE_ANALOG
  uint16_t level = sbMax >= sbMin ? (uint16_t)(sbMax - sbMin) : 0;
#else
  uint16_t level = sbHits;
#endif
  bool settling = !due(now, 0, SOUND_STARTUP_IGNORE_MS);
  bool loud = !settling && level >= SOUND_LEVEL_THRESHOLD;

  soundLastLevel = level;
  if (!settling && level > soundPeakLevel) soundPeakLevel = level;

  soundLoudCount -= soundRing[soundRingIdx];
  soundRing[soundRingIdx] = loud ? 1 : 0;
  soundLoudCount += soundRing[soundRingIdx];
  soundRingIdx = (uint8_t)((soundRingIdx + 1) % SOUND_BUCKETS);

  if (soundLoudCount >= SOUND_SUSTAIN_BUCKETS) {
    soundAlertActive = true;
    soundAlertUntilMs = now + SOUND_ALERT_HOLD_MS;
  } else if (soundAlertActive && (int32_t)(now - soundAlertUntilMs) >= 0) {
    soundAlertActive = false;
  }

  sbMin = 1023;
  sbMax = 0;
  sbHits = 0;
  sbStartMs = now;
}

static void updateSound(uint32_t now) {
  if (now != lastSampleMs) {  // at most one sample per millisecond
    lastSampleMs = now;
#if SOUND_MODE == SOUND_MODE_ANALOG
    uint16_t v = (uint16_t)analogRead(PIN_SOUND);
    if (v < sbMin) sbMin = v;
    if (v > sbMax) sbMax = v;
#else
    if (digitalRead(PIN_SOUND) == SOUND_DIGITAL_ACTIVE_LEVEL && sbHits < 65535) sbHits++;
#endif
  }
  if (due(now, sbStartMs, SOUND_BUCKET_MS)) closeSoundBucket(now);
}

// ---------------------------------------------------------------------------
// Status evaluation and alert log
// ---------------------------------------------------------------------------
static void printTelemetryHeader() {
  Serial.println(F("HEADER,time,uptime_s,temp_c,humidity_pct,sound_level,sound_loud_buckets,"
                   "status,reason,muted,sensor_ok"));
}

static void printEvent(const Stamp &t, const __FlashStringHelper *kind, const char *value) {
  char ts[9];
  fmtStamp(ts, sizeof(ts), t);
  Serial.print(F("EVENT,"));
  Serial.print(ts);
  Serial.print(',');
  Serial.print(millis() / 1000UL);
  Serial.print(',');
  Serial.print(kind);
  Serial.print(',');
  Serial.println(value);
}

static void recordAlert(uint32_t now, Reason reason) {
  lastAlertStamp = clockNow();
  lastAlertMs = now;
  lastAlertReason = reason;
  alertCount++;
  printEvent(lastAlertStamp, F("ALERT"), REASON_CODE[reason]);
}

static void evaluateStatus(uint32_t now) {
  Level lvl = tempLevel > humLevel ? tempLevel : humLevel;
  Reason reason = REASON_NONE;

  if (lvl > LEVEL_OK) {
    if (tempLevel >= humLevel) {
      reason = tempC > TEMP_IDEAL_MAX_C ? REASON_TEMP_HIGH : REASON_TEMP_LOW;
    } else {
      reason = humPct > HUM_IDEAL_MAX_PCT ? REASON_HUM_HIGH : REASON_HUM_LOW;
    }
  }
  if (!dhtOk && lvl < LEVEL_WARN) {
    lvl = LEVEL_WARN;
    reason = REASON_SENSOR;
  }
  if (soundAlertActive) {
    lvl = LEVEL_ALERT;
    reason = REASON_CRY;
  }

  if (lvl == LEVEL_ALERT && (statusLevel != LEVEL_ALERT || reason != statusReason)) {
    recordAlert(now, reason);
  }
  statusLevel = lvl;
  statusReason = reason;
}

// ---------------------------------------------------------------------------
// Outputs: LEDs and buzzer
// ---------------------------------------------------------------------------
static void updateLeds() {
  digitalWrite(PIN_LED_GREEN, statusLevel == LEVEL_OK);
  digitalWrite(PIN_LED_YELLOW, statusLevel == LEVEL_WARN);
  digitalWrite(PIN_LED_RED, statusLevel == LEVEL_ALERT);
}

static void buzzerWrite(bool on) {
#if BUZZER_ACTIVE
  digitalWrite(PIN_BUZZER, on);
#else
  if (on) {
    tone(PIN_BUZZER, BUZZER_TONE_HZ);
  } else {
    noTone(PIN_BUZZER);
  }
#endif
}

static void updateBuzzer(uint32_t now) {
  if (muted || statusLevel != LEVEL_ALERT) {
    buzzArmed = false;
    chirpsLeft = 0;
    if (buzzOn) {
      buzzOn = false;
      buzzerWrite(false);
    }
    return;
  }

  if (!buzzArmed) {  // alert just began (or buzzer just unmuted during one)
    buzzArmed = true;
    chirpsLeft = BUZZER_CHIRPS;
    buzzToggleMs = now - BUZZER_GAP_MS;
    buzzRepeatMs = now;
  } else if (chirpsLeft == 0 && !buzzOn && due(now, buzzRepeatMs, BUZZER_REPEAT_MS)) {
    chirpsLeft = BUZZER_CHIRPS;
    buzzRepeatMs = now;
  }

  if (buzzOn) {
    if (due(now, buzzToggleMs, BUZZER_CHIRP_MS)) {
      buzzOn = false;
      buzzerWrite(false);
      chirpsLeft--;
      buzzToggleMs = now;
    }
  } else if (chirpsLeft > 0 && due(now, buzzToggleMs, BUZZER_GAP_MS)) {
    buzzOn = true;
    buzzerWrite(true);
    buzzToggleMs = now;
  }
}

// ---------------------------------------------------------------------------
// LCD
// ---------------------------------------------------------------------------
static void lcdRow(uint8_t row, const char *s) {
  lcd.setCursor(0, row);
  uint8_t len = (uint8_t)strlen(s);
  for (uint8_t i = 0; i < 16; i++) lcd.write(i < len ? (uint8_t)s[i] : (uint8_t)' ');
}

static void lcdFlash(uint32_t now, const char *l0, const char *l1) {
  strncpy(flashLine0, l0, 16);
  flashLine0[16] = '\0';
  strncpy(flashLine1, l1, 16);
  flashLine1[16] = '\0';
  flashActive = true;
  flashUntilMs = now;
  lcdNextMs = now - LCD_REFRESH_MS;  // redraw immediately
}

static void drawLive(char *l0, char *l1, size_t n) {
  char t[8], h[8], ts[9];
  fmtFloat(t, sizeof(t), tempC, 1);
  fmtPct(h, sizeof(h), humPct);
  fmtStamp(ts, sizeof(ts), clockNow());
  snprintf(l0, n, "T:%sC H:%s%%", t, h);
  const char *status = dhtOk ? LEVEL_TEXT[statusLevel] : "DHT?";
  snprintf(l1, n, "%s %-5s %c", ts, status, muted ? 'M' : 'B');
}

static void drawLastAlert(uint32_t now, char *l0, char *l1, size_t n) {
  if (alertCount == 0) {
    snprintf(l0, n, "Last alert:");
    snprintf(l1, n, "None yet");
    return;
  }
  char ts[9];
  fmtStamp(ts, sizeof(ts), lastAlertStamp);
  snprintf(l0, n, "Last:%s", REASON_LABEL[lastAlertReason]);
  uint32_t ago = (now - lastAlertMs) / 1000UL;
  if (ago < 60UL) {
    snprintf(l1, n, "%s %us ago", ts, (unsigned)ago);
  } else if (ago < 3600UL) {
    snprintf(l1, n, "%s %um ago", ts, (unsigned)(ago / 60UL));
  } else {
    uint32_t hrs = ago / 3600UL;
    snprintf(l1, n, "%s %uh ago", ts, (unsigned)(hrs > 99UL ? 99UL : hrs));
  }
}

static void drawStats(char *l0, char *l1, size_t n) {
  char a[8], b[8];
  fmtFloat(a, sizeof(a), tempMin, 1);
  fmtFloat(b, sizeof(b), tempMax, 1);
  snprintf(l0, n, "Tmin%s max%s", a, b);
  fmtPct(a, sizeof(a), humMin);
  fmtPct(b, sizeof(b), humMax);
  snprintf(l1, n, "Hmin%s%% max%s%%", a, b);
}

static void drawSound(char *l0, char *l1, size_t n) {
  snprintf(l0, n, "Lvl %u Thr %u", (unsigned)soundLastLevel, (unsigned)SOUND_LEVEL_THRESHOLD);
  snprintf(l1, n, "Pk %u Ld %u/%u", (unsigned)soundPeakLevel, (unsigned)soundLoudCount,
           (unsigned)SOUND_SUSTAIN_BUCKETS);
}

static void updateLcd(uint32_t now) {
  if (!due(now, lcdNextMs, LCD_REFRESH_MS)) return;
  lcdNextMs = now;

  char l0[24], l1[24];
  if (flashActive) {
    if (!due(now, flashUntilMs, LCD_FLASH_MS)) {
      lcdRow(0, flashLine0);
      lcdRow(1, flashLine1);
      return;
    }
    flashActive = false;
  }

  switch (currentView) {
    case VIEW_LAST_ALERT: drawLastAlert(now, l0, l1, sizeof(l0)); break;
    case VIEW_STATS: drawStats(l0, l1, sizeof(l0)); break;
    case VIEW_SOUND: drawSound(l0, l1, sizeof(l0)); break;
    default: drawLive(l0, l1, sizeof(l0)); break;
  }
  lcdRow(0, l0);
  lcdRow(1, l1);
}

// ---------------------------------------------------------------------------
// Button: short press = next view, long press = toggle buzzer mute
// ---------------------------------------------------------------------------
static void toggleMute(uint32_t now) {
  muted = !muted;
  lcdFlash(now, "Buzzer:", muted ? "MUTED (quiet)" : "ON (alerts only)");
  printEvent(clockNow(), F("MUTE"), muted ? "1" : "0");
}

static void updateButton(uint32_t now) {
  bool raw = digitalRead(PIN_BUTTON) == LOW;
  if (raw != btnRaw) {
    btnRaw = raw;
    btnChangeMs = now;
  }
  if (raw != btnStable && due(now, btnChangeMs, BUTTON_DEBOUNCE_MS)) {
    btnStable = raw;
    if (btnStable) {
      btnPressedMs = now;
      btnLongFired = false;
    } else if (!btnLongFired) {
      currentView = (View)((currentView + 1) % VIEW_COUNT);
      flashActive = false;
      lcdNextMs = now - LCD_REFRESH_MS;
    }
  }
  if (btnStable && !btnLongFired && due(now, btnPressedMs, BUTTON_LONG_PRESS_MS)) {
    btnLongFired = true;
    toggleMute(now);
  }
}

// ---------------------------------------------------------------------------
// Telemetry: DATA rows (CSV, see HEADER) plus EVENT rows (ALERT / MUTE)
// ---------------------------------------------------------------------------
static void printOptionalFloat(float v, uint8_t decimals) {
  if (!isnan(v)) Serial.print(v, decimals);
}

static void updateTelemetry(uint32_t now) {
  if (!due(now, telemetryNextMs, TELEMETRY_INTERVAL_MS)) return;
  telemetryNextMs = now;

  char ts[9];
  fmtStamp(ts, sizeof(ts), clockNow());
  Serial.print(F("DATA,"));
  Serial.print(ts);
  Serial.print(',');
  Serial.print(now / 1000UL);
  Serial.print(',');
  printOptionalFloat(tempC, 1);
  Serial.print(',');
  printOptionalFloat(humPct, 0);
  Serial.print(',');
  Serial.print(soundLastLevel);
  Serial.print(',');
  Serial.print(soundLoudCount);
  Serial.print(',');
  Serial.print(LEVEL_TEXT[statusLevel]);
  Serial.print(',');
  Serial.print(REASON_CODE[statusReason]);
  Serial.print(',');
  Serial.print(muted ? 1 : 0);
  Serial.print(',');
  Serial.println(dhtOk ? 1 : 0);
}

// ---------------------------------------------------------------------------
// Arduino entry points
// ---------------------------------------------------------------------------
void setup() {
  Serial.begin(SERIAL_BAUD);

  pinMode(PIN_LED_GREEN, OUTPUT);
  pinMode(PIN_LED_YELLOW, OUTPUT);
  pinMode(PIN_LED_RED, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  buzzerWrite(false);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
#if SOUND_MODE == SOUND_MODE_DIGITAL
  pinMode(PIN_SOUND, INPUT);
#endif

#if LCD_MODE == LCD_MODE_I2C
  lcd.init();
  lcd.backlight();
#else
  lcd.begin(16, 2);
#endif

  // One-time boot splash and LED self-test (setup only; loop() never blocks).
  digitalWrite(PIN_LED_GREEN, HIGH);
  digitalWrite(PIN_LED_YELLOW, HIGH);
  digitalWrite(PIN_LED_RED, HIGH);
  rtcPresent = rtcInit();
  softBaseSec = compileTimeSeconds();
  lcdRow(0, "Nursery Monitor");
  lcdRow(1, rtcPresent ? "Clock: DS1302" : "Clock: software");
  delay(1200);

  dht.begin();
  uint32_t now = millis();
  lastDhtMs = now;
  sbStartMs = now;
  btnChangeMs = now;
  lcdNextMs = now - LCD_REFRESH_MS;
  telemetryNextMs = now;

  Serial.print(F("INFO,nursery_monitor,"));
  Serial.print(F(FIRMWARE_VERSION));
  Serial.print(F(",baud="));
  Serial.print(SERIAL_BAUD);
  Serial.print(F(",rtc="));
  Serial.println(rtcPresent ? F("ds1302") : F("software"));
  printTelemetryHeader();
}

void loop() {
  uint32_t now = millis();
  updateButton(now);
  updateSound(now);
  updateDht(now);
  evaluateStatus(now);
  updateLeds();
  updateBuzzer(now);
  updateLcd(now);
  updateTelemetry(now);
}
