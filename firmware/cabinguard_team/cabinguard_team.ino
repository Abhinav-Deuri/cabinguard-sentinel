// CabinGuard - team firmware, with dashboard integration.
// Dashboard changes vs. the original sketch are marked "DASHBOARD".
// Telemetry (every 1 s, 9600 baud):
//   T:31.2,H:48,D:8.5,OCC:1,LOCK:1,FAN:1,SRV:90,BUZ:2,THR:32.0,MODE:AUTO,SIL:0
//   BUZ = 0 off, 2 alarm (siren)
// ACTIVATION:
//   Seat empty                         -> green LED, everything off
//   Seat occupied, temp < threshold    -> green LED, no alarm (dashboard: MONITORING)
//   Seat occupied, temp >= threshold   -> red LED + siren + window down (90 deg) + fan ON
//     stays on until temp < threshold - 1 C (hysteresis)
//   Seat occupied, DHT11 NaN           -> same as hot (fail-safe)
//   Lock button (D12): press once = LOCKED, press again = UNLOCKED. Shown on dashboard;
//     only affects the alarm if REQUIRE_LOCK = true.
//   Humidity never affects the logic.
//   MODE = AUTO | VENT,  SIL = 1 when silenced
// Commands: SET:<temp>, VENT, SILENCE, AUTO
#include <DHT.h>
#include <Servo.h>

// Pin assignments
const uint8_t TRIG_PIN = 2;
const uint8_t ECHO_PIN = 3;
const uint8_t DHT_PIN = 4;
const uint8_t RELAY_PIN = 7;
const uint8_t BUZZER_PIN = 8;
const uint8_t SERVO_PIN = 9;
const uint8_t GREEN_LED_PIN = 10;
const uint8_t RED_LED_PIN = 11;
const uint8_t LOCK_BTN_PIN = 12;

// Explicitly DHT11
#define DHTTYPE DHT11
DHT dht(DHT_PIN, DHTTYPE);
Servo cabinServo;


// CabinGuard thresholds and timing constants
const float OCCUPIED_MAX_CM = 12.0;
const unsigned long LOCK_ALERT_DELAY_MS = 10000UL;
const unsigned long SENSOR_INTERVAL_MS = 1000UL;
const unsigned long BEEP_INTERVAL_MS = 250UL;   // siren step: alternates two tones
const unsigned int SIREN_LOW_HZ = 1400;
const unsigned int SIREN_HIGH_HZ = 2200;
const bool REQUIRE_LOCK = false;  // true: alarm also needs car LOCKED for > 10 s
const unsigned long DEBOUNCE_MS = 50UL;

float tempThreshold = 32.0;
bool manualVent = false;
bool silenced = false;
bool fanLatched = false;

unsigned long lastSensorMs = 0;
unsigned long lastBeepMs = 0;
unsigned long lockStartMs = 0;
bool lockTimerRunning = false;
bool beepState = false;
bool lastBtnReading = HIGH;
unsigned long lastBtnChangeMs = 0;

// Current telemetry values
float currentTempC = NAN;
float currentHumidity = NAN;
float distanceCm = 99.0;
int occupiedState = 0;
int lockedState = 0;
int fanState = 0;
int servoAngle = 0;
int buzzerState = 0;
int buzzerLevel = 0;   // DASHBOARD: steady alarm level 0/1/2 (buzzerState flickers while beeping)

String serialBuffer = "";

void setBuzzer(bool active, unsigned int freqHz) {
  if (active) {
    buzzerState = 1;
    tone(BUZZER_PIN, freqHz);
  } else {
    buzzerState = 0;
    noTone(BUZZER_PIN);
  }
}

float readUltrasonicCm() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  unsigned long duration = pulseIn(ECHO_PIN, HIGH, 30000UL);
  if (duration == 0) {
    return 99.0;
  }
  return (duration * 0.0343f) / 2.0f;
}

void sendTelemetry() {
  Serial.print("T:");
  if (isnan(currentTempC)) {
    Serial.print("NaN");
  } else {
    Serial.print(currentTempC, 1);
  }

  Serial.print(",H:");
  if (isnan(currentHumidity)) {
    Serial.print("NaN");
  } else {
    Serial.print(currentHumidity, 0);
  }

  Serial.print(",D:");
  Serial.print(distanceCm, 1);
  Serial.print(",OCC:");
  Serial.print(occupiedState);
  Serial.print(",LOCK:");
  Serial.print(lockedState);
  Serial.print(",FAN:");
  Serial.print(fanState);
  Serial.print(",SRV:");
  Serial.print(servoAngle);
  // DASHBOARD: steady level + threshold/mode/silence so the dashboard can confirm commands
  Serial.print(",BUZ:");
  Serial.print(buzzerLevel);
  Serial.print(",THR:");
  Serial.print(tempThreshold, 1);
  Serial.print(",MODE:");
  Serial.print(manualVent ? "VENT" : "AUTO");
  Serial.print(",SIL:");
  Serial.println(silenced ? 1 : 0);
}

void processCommand(String cmd) {
  cmd.trim();
  cmd.toUpperCase();
  if (cmd.length() == 0) return;

  if (cmd.startsWith("SET:")) {
    float newThresh = cmd.substring(4).toFloat();
    if (newThresh > 5.0f && newThresh < 80.0f) {
      tempThreshold = newThresh;
      if (!isnan(currentTempC) && currentTempC < (tempThreshold - 1.0f)) {
        fanLatched = false;
      }
    }
  } else if (cmd == "VENT") {
    manualVent = true;
    silenced = false;
  } else if (cmd == "SILENCE") {
    silenced = true;
    manualVent = false;
    setBuzzer(false, 0);
  } else if (cmd == "AUTO") {
    manualVent = false;
    silenced = false;
  }

  updateCabinGuardOutputs();  // DASHBOARD: echo the new state, not the old one
  sendTelemetry();
}

void pollSerial() {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      if (serialBuffer.length() > 0) {
        processCommand(serialBuffer);
        serialBuffer = "";
      }
    } else if (serialBuffer.length() < 32) {  // DASHBOARD: cap buffer against line noise
      serialBuffer += c;
    }
  }
}

void updateCabinGuardOutputs() {
  bool dhtFailed = isnan(currentTempC);

  if (lockedState == 1) {
    if (!lockTimerRunning) {
      lockTimerRunning = true;
      lockStartMs = millis();
    }
  } else {
    lockTimerRunning = false;
    lockStartMs = 0;
  }
  bool lockedLongEnough = lockTimerRunning && ((millis() - lockStartMs) > LOCK_ALERT_DELAY_MS);
  bool childPresent = (occupiedState == 1) && (!REQUIRE_LOCK || lockedLongEnough);

  // Hysteresis: hot from >= threshold until it drops below threshold - 1 C
  if (!dhtFailed) {
    if (currentTempC >= tempThreshold) fanLatched = true;
    else if (currentTempC < (tempThreshold - 1.0f)) fanLatched = false;
  }
  bool hot = dhtFailed || fanLatched;

  bool alarm = childPresent && hot;   // the ONLY condition that triggers red LED + siren + window + fan

  fanState = (alarm || manualVent) ? 1 : 0;
  digitalWrite(RELAY_PIN, fanState ? HIGH : LOW);

  servoAngle = (alarm || manualVent) ? 90 : 0;
  cabinServo.write(servoAngle);

  digitalWrite(RED_LED_PIN, alarm ? HIGH : LOW);
  digitalWrite(GREEN_LED_PIN, alarm ? LOW : HIGH);

  if (!alarm) silenced = false;       // re-arm SILENCE for the next alarm
  buzzerLevel = (alarm && !silenced) ? 2 : 0;

  if (buzzerLevel == 2) {
    unsigned long now = millis();
    if (now - lastBeepMs >= BEEP_INTERVAL_MS) {
      lastBeepMs = now;
      beepState = !beepState;
    }
    setBuzzer(true, beepState ? SIREN_HIGH_HZ : SIREN_LOW_HZ);
  } else {
    beepState = false;
    setBuzzer(false, 0);
  }
}

void setup() {
  Serial.begin(9600);

  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(RELAY_PIN, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(GREEN_LED_PIN, OUTPUT);
  pinMode(RED_LED_PIN, OUTPUT);
  pinMode(LOCK_BTN_PIN, INPUT_PULLUP);

  digitalWrite(RELAY_PIN, LOW);
  digitalWrite(GREEN_LED_PIN, LOW);
  digitalWrite(RED_LED_PIN, LOW);
  noTone(BUZZER_PIN);

  cabinServo.attach(SERVO_PIN);
  cabinServo.write(0);

  dht.begin();
}

void loop() {
  pollSerial();

  // Lock button toggles: press once = LOCKED, press again = UNLOCKED
  bool reading = digitalRead(LOCK_BTN_PIN);
  if (reading != lastBtnReading && millis() - lastBtnChangeMs > DEBOUNCE_MS) {
    lastBtnChangeMs = millis();
    if (reading == LOW) lockedState = lockedState ? 0 : 1;
    lastBtnReading = reading;
  }

  unsigned long now = millis();
  if (now - lastSensorMs >= SENSOR_INTERVAL_MS) {
    lastSensorMs = now;

    distanceCm = readUltrasonicCm();
    occupiedState = (distanceCm < OCCUPIED_MAX_CM) ? 1 : 0;

    currentHumidity = dht.readHumidity();
    currentTempC = dht.readTemperature();

    updateCabinGuardOutputs();
    sendTelemetry();
  } else {
    updateCabinGuardOutputs();
  }
}
