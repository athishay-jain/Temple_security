#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <Servo.h> // Standard library (works for ESP8266 if configured right)

ESP8266WebServer server(80);

// ==== Pin Definitions (Using GPIO numbers for safety) ====
// D5 = GPIO 14, D6 = GPIO 12, D7 = GPIO 13
const int trigPin = 14;   // D5
const int echoPin = 12;   // D6
const int buzzerPin = 13; // D7

// D1 = GPIO 5, D2 = GPIO 4
const int servo1Pin = 5;  // D1
const int servo2Pin = 4;  // D2

// ==== Servo Objects ====
Servo servo1;
Servo servo2;

// ==== Alert Control ====
bool obstacleDetected = false;
unsigned long lastCheck = 0;
unsigned long buzzerStart = 0;
bool buzzerActive = false;

const unsigned long checkInterval = 500;
const unsigned long buzzerDuration = 10000;
const float distanceThreshold = 3.4;

// ---- Measure Distance ----
long measureDistance() {
  digitalWrite(trigPin, LOW);
  delayMicroseconds(2);
  digitalWrite(trigPin, HIGH);
  delayMicroseconds(10);
  digitalWrite(trigPin, LOW);
  long duration = pulseIn(echoPin, HIGH, 20000); 
  return duration * 0.034 / 2;
}

// ---- Web Handlers ----
void handleRoot() {
  server.send(200, "text/plain", "NodeMCU Door System Online");
}

void handleAlert() {
  if (obstacleDetected) {
    server.send(200, "application/json", "{\"alert\":\"Alert active! Obstacle detected.\"}");
    obstacleDetected = false;
  } else {
    server.send(200, "application/json", "{\"alert\":\"No alert\"}");
  }
}

// ---- UNLOCK: 90 degrees ----
void handleUnlock() {
  servo1.write(90);
  servo2.write(90);
  Serial.println("Action: UNLOCK (90 degrees)");
  server.send(200, "text/plain", "Unlocked");
}

// ---- LOCK: 0 degrees ----
void handleLock() {
  servo1.write(0);
  servo2.write(0);
  Serial.println("Action: LOCK (0 degrees)");
  server.send(200, "text/plain", "Locked");
}

void setup() {
  Serial.begin(115200);

  // -- Pin Setup --
  pinMode(trigPin, OUTPUT);
  pinMode(echoPin, INPUT);
  pinMode(buzzerPin, OUTPUT);
  digitalWrite(buzzerPin, LOW);

  // -- Servo Setup (THE FIX) --
  // We use (pin, 500, 2400) to set the correct pulse width for SG90/MG90 servos
  servo1.attach(servo1Pin, 500, 2400);
  servo2.attach(servo2Pin, 500, 2400);
  
  // Set initial state
  servo1.write(0);
  servo2.write(0);

  // -- WiFi Setup --
  WiFi.mode(WIFI_AP);
  IPAddress local_IP(192, 168, 4, 1);
  IPAddress gateway(192, 168, 4, 1);
  IPAddress subnet(255, 255, 255, 0);
  WiFi.softAPConfig(local_IP, gateway, subnet);
  WiFi.softAP("NodeMCU_Door_System", "12345678");

  Serial.println("\nAP Started.");
  Serial.println(WiFi.softAPIP());

  server.on("/", handleRoot);
  server.on("/alert", handleAlert);
  server.on("/unlock", handleUnlock);
  server.on("/lock", handleLock);
  
  server.begin();
  Serial.println("HTTP server started");
}

void loop() {
  server.handleClient();

  unsigned long now = millis();
  if (now - lastCheck >= checkInterval) {
    lastCheck = now;
    long distance = measureDistance();

    if (distance > 0 && distance < distanceThreshold && !buzzerActive) {
      obstacleDetected = true;
      buzzerActive = true;
      buzzerStart = now;
      digitalWrite(buzzerPin, HIGH);
      Serial.println("Obstacle! Buzzer ON");
    }
  }

  if (buzzerActive && (millis() - buzzerStart >= buzzerDuration)) {
    digitalWrite(buzzerPin, LOW);
    buzzerActive = false;
    Serial.println("Buzzer OFF");
  }
}

