/*
 ============================================================
   TEMPLE PROTECTION SYSTEM
   ESP32 - Dual Servo Door Lock with Intrusion Detection
 ============================================================
   Hardware:
     - 2x SG90 Servo Motors  (Door Left & Door Right)
     - HC-SR04 Ultrasonic Sensor
     - Passive Buzzer
     - Green LED  (Door Open indicator)
     - Red LED    (Door Locked / Alert indicator)

   WiFi: Access Point Mode
   IP  : 192.168.1.4
   Endpoints:
     GET /alert  -> Buzzer 7s + LEDs blink
     GET /unlock -> Open doors (servos 90°)
     GET /lock   -> Close doors (servos 0°)
 ============================================================
*/

#include <WiFi.h>
#include <WebServer.h>
#include <ESP32Servo.h>

// ─────────────────────────────────────────────
//  PIN DEFINITIONS
// ─────────────────────────────────────────────
#define SERVO_LEFT_PIN    18   // Left door servo signal
#define SERVO_RIGHT_PIN   19   // Right door servo signal

#define TRIG_PIN          25   // Ultrasonic TRIG
#define ECHO_PIN          26   // Ultrasonic ECHO

#define BUZZER_PIN        27   // Passive buzzer
#define LED_GREEN_PIN     32   // Green LED  (Open)
#define LED_RED_PIN       33   // Red LED    (Locked / Alert)

// ─────────────────────────────────────────────
//  CONFIGURATION
// ─────────────────────────────────────────────
const char* AP_SSID     = "TempleGuard";
const char* AP_PASSWORD = "temple123";   // min 8 chars; set "" for open AP

IPAddress local_IP(192, 168, 1, 4);
IPAddress gateway(192, 168, 1, 1);
IPAddress subnet(255, 255, 255, 0);

const float THRESHOLD_DISTANCE_CM = 30.0;  // Td = 30 cm
const unsigned long ALERT_DURATION_MS = 7000; // 7 seconds

// Servo angles
const int SERVO_OPEN_ANGLE  = 90;  // Door open
const int SERVO_CLOSE_ANGLE = 0;   // Door closed

// ─────────────────────────────────────────────
//  OBJECTS
// ─────────────────────────────────────────────
WebServer server(80);
Servo servoLeft;
Servo servoRight;

// ─────────────────────────────────────────────
//  STATE
// ─────────────────────────────────────────────
bool doorLocked       = true;   // true = locked/closed
bool alertActive      = false;
unsigned long alertStartTime = 0;

// Ultrasonic non-blocking
unsigned long lastDistanceCheck = 0;
const unsigned long DISTANCE_INTERVAL = 500; // check every 500 ms

// LED blink state
bool ledBlinkState = false;
unsigned long lastBlinkTime = 0;
const unsigned long BLINK_INTERVAL = 200; // ms

// ─────────────────────────────────────────────
//  PASSIVE BUZZER — tone via ledc
// ─────────────────────────────────────────────
#define BUZZER_CHANNEL  0
#define BUZZER_FREQ     1000   // Hz for alert tone
#define BUZZER_RES      8      // 8-bit resolution

void buzzerOn(uint32_t freq = BUZZER_FREQ) {
  ledcSetup(BUZZER_CHANNEL, freq, BUZZER_RES);
  ledcAttachPin(BUZZER_PIN, BUZZER_CHANNEL);
  ledcWrite(BUZZER_CHANNEL, 128); // 50% duty cycle
}

void buzzerOff() {
  ledcWrite(BUZZER_CHANNEL, 0);
  ledcDetachPin(BUZZER_PIN);
}

// ─────────────────────────────────────────────
//  ALERT — starts a 7-second alert sequence
// ─────────────────────────────────────────────
void startAlert() {
  if (alertActive) return;       // already alerting
  alertActive    = true;
  alertStartTime = millis();
  buzzerOn(BUZZER_FREQ);
  Serial.println("[ALERT] Started!");
}

void stopAlert() {
  alertActive = false;
  buzzerOff();
  // Restore LED state based on door position
  updateLEDs();
  Serial.println("[ALERT] Stopped.");
}

// ─────────────────────────────────────────────
//  LED CONTROL
// ─────────────────────────────────────────────
void updateLEDs() {
  if (doorLocked) {
    digitalWrite(LED_GREEN_PIN, LOW);
    digitalWrite(LED_RED_PIN,   HIGH);
  } else {
    digitalWrite(LED_GREEN_PIN, HIGH);
    digitalWrite(LED_RED_PIN,   LOW);
  }
}

// ─────────────────────────────────────────────
//  SERVO DOOR CONTROL
// ─────────────────────────────────────────────
void openDoors() {
  servoLeft.write(SERVO_OPEN_ANGLE);
  servoRight.write(SERVO_OPEN_ANGLE);
  doorLocked = false;
  updateLEDs();
  Serial.println("[DOOR] Unlocked / Opened (90°)");
}

void closeDoors() {
  servoLeft.write(SERVO_CLOSE_ANGLE);
  servoRight.write(SERVO_CLOSE_ANGLE);
  doorLocked = true;
  updateLEDs();
  Serial.println("[DOOR] Locked / Closed (0°)");
}

// ─────────────────────────────────────────────
//  ULTRASONIC SENSOR — non-blocking read
// ─────────────────────────────────────────────
float readDistance() {
  // Send 10µs pulse
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  // Read echo with 30 ms timeout (avoids blocking forever)
  long duration = pulseIn(ECHO_PIN, HIGH, 30000);
  if (duration == 0) return 999.0; // no echo = far away
  float distance = (duration * 0.0343) / 2.0;
  return distance;
}

// ─────────────────────────────────────────────
//  HTML WEB PAGE — Control Panel
// ─────────────────────────────────────────────
String buildPage(String message = "") {
  String doorStatus  = doorLocked ? "LOCKED 🔒" : "UNLOCKED 🔓";
  String statusColor = doorLocked ? "#e53e3e" : "#38a169";

  String html = R"rawhtml(
<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8"/>
  <meta name="viewport" content="width=device-width, initial-scale=1.0"/>
  <title>Temple Guardian</title>
  <style>
    @import url('https://fonts.googleapis.com/css2?family=Cinzel:wght@700;900&family=Crimson+Pro:wght@400;600&display=swap');
    :root {
      --gold: #c9a84c;
      --deep: #0d0a05;
      --surface: #1a1408;
      --border: #3d2e0e;
      --red: #c53030;
      --green: #276749;
      --text: #e8d5a0;
      --muted: #a08c5a;
    }
    * { margin:0; padding:0; box-sizing:border-box; }
    body {
      background: var(--deep);
      font-family: 'Crimson Pro', serif;
      color: var(--text);
      min-height: 100vh;
      display: flex;
      flex-direction: column;
      align-items: center;
      justify-content: center;
      padding: 20px;
      background-image:
        radial-gradient(ellipse at top, #2a1f05 0%, transparent 60%),
        repeating-linear-gradient(
          0deg,
          transparent,
          transparent 40px,
          rgba(201,168,76,0.03) 40px,
          rgba(201,168,76,0.03) 41px
        );
    }
    .temple-top {
      text-align: center;
      margin-bottom: 32px;
    }
    .temple-top .emblem {
      font-size: 64px;
      display: block;
      margin-bottom: 8px;
      filter: drop-shadow(0 0 16px rgba(201,168,76,0.5));
    }
    h1 {
      font-family: 'Cinzel', serif;
      font-size: clamp(20px, 5vw, 32px);
      color: var(--gold);
      letter-spacing: 4px;
      text-transform: uppercase;
      text-shadow: 0 0 20px rgba(201,168,76,0.4);
    }
    .subtitle {
      font-size: 14px;
      color: var(--muted);
      letter-spacing: 3px;
      margin-top: 4px;
    }
    .card {
      background: var(--surface);
      border: 1px solid var(--border);
      border-radius: 8px;
      padding: 28px 32px;
      width: 100%;
      max-width: 420px;
      box-shadow: 0 8px 40px rgba(0,0,0,0.6), inset 0 1px 0 rgba(201,168,76,0.1);
    }
    .status-row {
      display: flex;
      align-items: center;
      justify-content: space-between;
      background: rgba(0,0,0,0.3);
      border: 1px solid var(--border);
      border-radius: 6px;
      padding: 12px 16px;
      margin-bottom: 24px;
    }
    .status-label {
      font-family: 'Cinzel', serif;
      font-size: 11px;
      letter-spacing: 3px;
      color: var(--muted);
      text-transform: uppercase;
    }
    .status-value {
      font-family: 'Cinzel', serif;
      font-size: 15px;
      font-weight: 700;
      color: )rawhtml";

  html += statusColor;
  html += R"rawhtml(;
    }
    .btn-grid {
      display: grid;
      grid-template-columns: 1fr 1fr;
      gap: 12px;
      margin-bottom: 12px;
    }
    .btn {
      display: block;
      width: 100%;
      padding: 14px 10px;
      border: none;
      border-radius: 6px;
      font-family: 'Cinzel', serif;
      font-size: 13px;
      letter-spacing: 2px;
      text-transform: uppercase;
      text-decoration: none;
      text-align: center;
      cursor: pointer;
      transition: all 0.2s;
      font-weight: 700;
    }
    .btn-unlock {
      background: var(--green);
      color: #c6f6d5;
      border: 1px solid #2f855a;
    }
    .btn-unlock:hover { background: #2f855a; box-shadow: 0 0 16px rgba(56,161,105,0.4); }
    .btn-lock {
      background: #742a2a;
      color: #fed7d7;
      border: 1px solid var(--red);
    }
    .btn-lock:hover { background: var(--red); box-shadow: 0 0 16px rgba(197,48,48,0.4); }
    .btn-alert {
      grid-column: 1 / -1;
      background: #7b341e;
      color: #feebc8;
      border: 1px solid #c05621;
      padding: 16px;
      font-size: 14px;
      letter-spacing: 3px;
    }
    .btn-alert:hover { background: #c05621; box-shadow: 0 0 20px rgba(192,86,33,0.5); }
    .msg-box {
      background: rgba(201,168,76,0.08);
      border: 1px solid rgba(201,168,76,0.25);
      border-radius: 6px;
      padding: 10px 14px;
      margin-top: 16px;
      font-size: 13px;
      color: var(--gold);
      text-align: center;
      letter-spacing: 1px;
    }
    .divider {
      border: none;
      border-top: 1px solid var(--border);
      margin: 20px 0;
    }
    .info-row {
      display: flex;
      justify-content: space-between;
      font-size: 12px;
      color: var(--muted);
      letter-spacing: 1px;
    }
    .footer {
      margin-top: 24px;
      font-size: 11px;
      color: var(--muted);
      letter-spacing: 2px;
      text-align: center;
    }
  </style>
</head>
<body>
  <div class="temple-top">
    <span class="emblem">🛕</span>
    <h1>Temple Guardian</h1>
    <p class="subtitle">Protection System v1.0</p>
  </div>

  <div class="card">
    <div class="status-row">
      <span class="status-label">Door Status</span>
      <span class="status-value">)rawhtml";

  html += doorStatus;
  html += R"rawhtml(</span>
    </div>

    <div class="btn-grid">
      <a class="btn btn-unlock" href="/unlock">⬆ Unlock</a>
      <a class="btn btn-lock"   href="/lock">⬇ Lock</a>
      <a class="btn btn-alert"  href="/alert">⚠ ALERT — Activate Alarm</a>
    </div>
)rawhtml";

  if (message.length() > 0) {
    html += "<div class=\"msg-box\">" + message + "</div>";
  }

  html += R"rawhtml(
    <hr class="divider"/>
    <div class="info-row">
      <span>IP Address</span>
      <span>192.168.1.4</span>
    </div>
    <div class="info-row" style="margin-top:6px">
      <span>Threshold</span>
      <span>30 cm</span>
    </div>
    <div class="info-row" style="margin-top:6px">
      <span>Alert Duration</span>
      <span>7 seconds</span>
    </div>
  </div>

  <p class="footer">SSID: TempleGuard &nbsp;|&nbsp; 192.168.1.4</p>
</body>
</html>
)rawhtml";

  return html;
}

// ─────────────────────────────────────────────
//  WEB SERVER HANDLERS
// ─────────────────────────────────────────────
void handleRoot() {
  server.send(200, "text/html", buildPage());
}

void handleUnlock() {
  openDoors();
  server.send(200, "text/html", buildPage("✔ Doors Unlocked &amp; Opened"));
}

void handleLock() {
  closeDoors();
  server.send(200, "text/html", buildPage("✔ Doors Locked &amp; Closed"));
}

void handleAlert() {
  startAlert();
  server.send(200, "text/html", buildPage("⚠ ALERT Activated — Alarm running for 7 seconds"));
}

void handleNotFound() {
  server.send(404, "text/plain", "404 - Not Found");
}

// ─────────────────────────────────────────────
//  SETUP
// ─────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n=== Temple Protection System ===");

  // GPIO setup
  pinMode(TRIG_PIN,      OUTPUT);
  pinMode(ECHO_PIN,      INPUT);
  pinMode(LED_GREEN_PIN, OUTPUT);
  pinMode(LED_RED_PIN,   OUTPUT);
  // Buzzer pin will be managed by ledcAttachPin dynamically

  // Servo setup — ESP32Servo library
  ESP32PWM::allocateTimer(0);
  ESP32PWM::allocateTimer(1);
  servoLeft.setPeriodHertz(50);            // standard 50 Hz servo
  servoRight.setPeriodHertz(50);
  servoLeft.attach(SERVO_LEFT_PIN,  500, 2400);  // min/max pulse width µs
  servoRight.attach(SERVO_RIGHT_PIN, 500, 2400);

  // Initial state: Locked
  closeDoors();

  // WiFi Access Point
  Serial.println("[WiFi] Starting Access Point...");
  WiFi.softAPConfig(local_IP, gateway, subnet);
  WiFi.softAP(AP_SSID, AP_PASSWORD[0] ? AP_PASSWORD : nullptr);
  Serial.print("[WiFi] AP IP: ");
  Serial.println(WiFi.softAPIP());

  // Routes
  server.on("/",       handleRoot);
  server.on("/unlock", handleUnlock);
  server.on("/lock",   handleLock);
  server.on("/alert",  handleAlert);
  server.onNotFound(handleNotFound);
  server.begin();
  Serial.println("[HTTP] Server started on port 80");
  Serial.println("[READY] System operational.");
}

// ─────────────────────────────────────────────
//  LOOP
// ─────────────────────────────────────────────
void loop() {
  server.handleClient();

  unsigned long now = millis();

  // ── 1. Alert auto-stop after 7 seconds ──
  if (alertActive && (now - alertStartTime >= ALERT_DURATION_MS)) {
    stopAlert();
  }

  // ── 2. LED blinking during alert ──
  if (alertActive) {
    if (now - lastBlinkTime >= BLINK_INTERVAL) {
      lastBlinkTime = now;
      ledBlinkState = !ledBlinkState;
      digitalWrite(LED_GREEN_PIN, ledBlinkState ? HIGH : LOW);
      digitalWrite(LED_RED_PIN,   ledBlinkState ? LOW  : HIGH);
    }
  }

  // ── 3. Ultrasonic check (only when LOCKED) ──
  if (!alertActive && doorLocked && (now - lastDistanceCheck >= DISTANCE_INTERVAL)) {
    lastDistanceCheck = now;
    float dist = readDistance();
    Serial.printf("[SONAR] Distance: %.1f cm\n", dist);

    if (dist < THRESHOLD_DISTANCE_CM) {
      Serial.println("[INTRUSION] Object within Td! Triggering alert.");
      startAlert();
    }
  }
}
