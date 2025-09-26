// Barrier Gate Async — ESP8266 (Wemos D1 Mini)
// Features:
// - Async webserver + WebSocket
// - Dashboard realtime (sensors, state, servo pos)
// - Config form (thresholds, timers, servo angles, mode smooth/direct)
// - Save/load config to LittleFS (/config.json)

#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ESPAsyncTCP.h>          // ESPAsyncTCP for ESP8266
#include <ESPAsyncWebServer.h>
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <Servo.h>

// ====== WiFi AP ======
const char* ap_ssid = "BarrierGate-ESP";
const char* ap_pass = "12345678";
IPAddress apIP(192,168,4,1);

// ====== Pins ======
#define SERVO_PIN D5
#define LED_PIN   D4
#define TRIG1     D6
#define ECHO1     D7
#define TRIG2     D1
#define ECHO2     D2

// ====== Async server & ws ======
AsyncWebServer server(80);
AsyncWebSocket ws("/ws");

// ====== Config struct ======
struct Config {
  int distThreshold1 = 60;
  int distThreshold2 = 45;
  unsigned long detectTime = 3000;
  unsigned long passedTime = 1000;
  unsigned long timeoutClose = 15000;
  int servoOpen = 180;
  int servoClose = 0;
  String mode = "smooth"; // "smooth" or "direct"
} config;

// ====== System vars ======
Servo gateServo;
bool smoothMode = true;
int servoPos = 0;

enum GateState { GATE_CLOSED, GATE_OPEN };
GateState gateState = GATE_CLOSED;

unsigned long detectStart = 0;
unsigned long openTime = 0;
unsigned long passedTimeStart = 0;
bool objectPassed = false;
unsigned long lastSensorRead = 0;
const unsigned long sensorInterval = 80; //ms
// broadcasting interval
const unsigned long BROADCAST_INTERVAL = 500; // ms
unsigned long lastBroadcast = 0;

// ====== LittleFS config file ======
const char *CONFIG_PATH = "/config.json";

bool saveConfig() {
  File f = LittleFS.open(CONFIG_PATH, "w");
  if (!f) return false;
  StaticJsonDocument<384> doc;
  doc["distThreshold1"] = config.distThreshold1;
  doc["distThreshold2"] = config.distThreshold2;
  doc["detectTime"] = config.detectTime;
  doc["passedTime"] = config.passedTime;
  doc["timeoutClose"] = config.timeoutClose;
  doc["servoOpen"] = config.servoOpen;
  doc["servoClose"] = config.servoClose;
  doc["mode"] = config.mode;
  if (serializeJson(doc, f) == 0) {
    f.close();
    return false;
  }
  f.close();
  Serial.println("Config saved to LittleFS");
  return true;
}

bool loadConfig() {
  if (!LittleFS.exists(CONFIG_PATH)) {
    Serial.println("Config not found, using defaults");
    saveConfig(); // create one
    return false;
  }
  File f = LittleFS.open(CONFIG_PATH, "r");
  if (!f) {
    Serial.println("Failed open config");
    return false;
  }
  StaticJsonDocument<384> doc;
  DeserializationError err = deserializeJson(doc, f);
  f.close();
  if (err) {
    Serial.println("Failed parse config, using defaults");
    return false;
  }
  config.distThreshold1 = doc["distThreshold1"] | config.distThreshold1;
  config.distThreshold2 = doc["distThreshold2"] | config.distThreshold2;
  config.detectTime = doc["detectTime"] | config.detectTime;
  config.passedTime = doc["passedTime"] | config.passedTime;
  config.timeoutClose = doc["timeoutClose"] | config.timeoutClose;
  config.servoOpen = doc["servoOpen"] | config.servoOpen;
  config.servoClose = doc["servoClose"] | config.servoClose;
  config.mode = String((const char*) (doc["mode"] | config.mode.c_str()));
  Serial.println("Config loaded: ");
  Serial.printf("d1=%d d2=%d dt=%lu pt=%lu tc=%lu so=%d sc=%d mode=%s\n",
    config.distThreshold1, config.distThreshold2, config.detectTime, config.passedTime,
    config.timeoutClose, config.servoOpen, config.servoClose, config.mode.c_str());
  return true;
}

// ====== Sensor read ======
long readDistance(int trigPin, int echoPin) {
  digitalWrite(trigPin, LOW);
  delayMicroseconds(2);
  digitalWrite(trigPin, HIGH);
  delayMicroseconds(10);
  digitalWrite(trigPin, LOW);
  long duration = pulseIn(echoPin, HIGH, 20000); // 20ms timeout
  long distance = duration * 0.034 / 2;
  return (distance == 0) ? 999 : distance;
}

// ====== Servo helpers ======
void setSmoothModeFromConfig() {
  smoothMode = (config.mode == "smooth");
}

unsigned long servoMoveTime = 0;
const int servoStep = 5; // Step pergerakan servo
int servoTarget = 0;

void moveServoTo(int target) {
  target = constrain(target, 0, 180);
  servoTarget = target;
  servoMoveTime = millis();
}

void handleServoMovement() {
  if (servoPos != servoTarget) {
    if (millis() - servoMoveTime >= 10) { // Interval waktu per step
      if (smoothMode) {
        if (servoPos < servoTarget) {
          servoPos = min(servoPos + servoStep, servoTarget);
        } else if (servoPos > servoTarget) {
          servoPos = max(servoPos - servoStep, servoTarget);
        }
        gateServo.write(servoPos);
      } else {
        servoPos = servoTarget;
        gateServo.write(servoPos);
      }
      servoMoveTime = millis();
    }
  }
}

void setGate(bool open) {
  if (open) {
    moveServoTo(config.servoOpen);
    gateState = GATE_OPEN;
    openTime = millis();
    Serial.println("Gate OPEN");
  } else {
    moveServoTo(config.servoClose);
    gateState = GATE_CLOSED;
    Serial.println("Gate CLOSED");
  }
}

// ====== WebSocket events ======
void handleWsMessage(void *arg, uint8_t *data, size_t len) {
  // not used here
}

void onWsEvent(AsyncWebSocket * serverPtr, AsyncWebSocketClient * client,
               AwsEventType type, void * arg, uint8_t * data, size_t len) {
  if (type == WS_EVT_CONNECT) {
    Serial.printf("WS: client #%u connected\n", client->id());
    // send immediate status and config
    DynamicJsonDocument doc(512);
    // status
    doc["type"] = "status";
    doc["s1"] = readDistance(TRIG1, ECHO1); // quick sample
    doc["s2"] = readDistance(TRIG2, ECHO2);
    doc["state"] = (gateState == GATE_OPEN) ? "OPEN" : "CLOSED";
    doc["servoPos"] = servoPos;
    serializeJson(doc, Serial); Serial.println();
    String out; serializeJson(doc, out);
    client->text(out);
    // also send config
    DynamicJsonDocument cdoc(384);
    cdoc["type"] = "config";
    cdoc["distThreshold1"] = config.distThreshold1;
    cdoc["distThreshold2"] = config.distThreshold2;
    cdoc["detectTime"] = config.detectTime;
    cdoc["passedTime"] = config.passedTime;
    cdoc["timeoutClose"] = config.timeoutClose;
    cdoc["servoOpen"] = config.servoOpen;
    cdoc["servoClose"] = config.servoClose;
    cdoc["mode"] = config.mode;
    String cout; serializeJson(cdoc, cout);
    client->text(cout);
  } else if (type == WS_EVT_DATA) {
    AwsFrameInfo *info = (AwsFrameInfo*)arg;
    if (info->final && info->opcode == WS_TEXT) {
      String msg = String((char*)data).substring(0, len);
      msg.trim();
      Serial.println("WS recv: " + msg);
      // simple commands: open, close, smooth, direct, getConfig
      if (msg == "open") setGate(true);
      else if (msg == "close") setGate(false);
      else if (msg == "smooth") { config.mode = "smooth"; setSmoothModeFromConfig(); saveConfig(); }
      else if (msg == "direct") { config.mode = "direct"; setSmoothModeFromConfig(); saveConfig(); }
      else if (msg == "getConfig") {
        DynamicJsonDocument cdoc(384);
        cdoc["type"] = "config";
        cdoc["distThreshold1"] = config.distThreshold1;
        cdoc["distThreshold2"] = config.distThreshold2;
        cdoc["detectTime"] = config.detectTime;
        cdoc["passedTime"] = config.passedTime;
        cdoc["timeoutClose"] = config.timeoutClose;
        cdoc["servoOpen"] = config.servoOpen;
        cdoc["servoClose"] = config.servoClose;
        cdoc["mode"] = config.mode;
        String cout; serializeJson(cdoc, cout);
        client->text(cout);
      } else {
        // if msg looks like JSON (config update) try parse
        DynamicJsonDocument doc(512);
        DeserializationError err = deserializeJson(doc, msg);
        if (!err && doc.containsKey("saveConfig")) {
          // expected keys inside
          config.distThreshold1 = doc["distThreshold1"] | config.distThreshold1;
          config.distThreshold2 = doc["distThreshold2"] | config.distThreshold2;
          config.detectTime = doc["detectTime"] | config.detectTime;
          config.passedTime = doc["passedTime"] | config.passedTime;
          config.timeoutClose = doc["timeoutClose"] | config.timeoutClose;
          config.servoOpen = doc["servoOpen"] | config.servoOpen;
          config.servoClose = doc["servoClose"] | config.servoClose;
          config.mode = String((const char*) (doc["mode"] | config.mode.c_str()));
          saveConfig();
          setSmoothModeFromConfig();
          // acknowledge
          DynamicJsonDocument ack(128);
          ack["type"] = "ack";
          ack["status"] = "ok";
          String a; serializeJson(ack, a);
          client->text(a);
        }
      }
    }
  }
}

// ====== HTTP endpoints: serve static files from LittleFS, config API and save endpoint ======

// note: index.html / style.css / app.js must be uploaded to LittleFS data/
void handleSave(AsyncWebServerRequest *request) {
  // not used; body handled in onSaveBody
  request->send(200, "text/plain", "Use /save JSON POST via body");
}

void onSaveBody(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
  DynamicJsonDocument doc(512);
  DeserializationError err = deserializeJson(doc, (const char*)data, len);
  if (err) {
    request->send(400, "text/plain", "Invalid JSON");
    return;
  }
  if (doc["saveConfig"] | false) {
    config.distThreshold1 = doc["distThreshold1"] | config.distThreshold1;
    config.distThreshold2 = doc["distThreshold2"] | config.distThreshold2;
    config.detectTime = doc["detectTime"] | config.detectTime;
    config.passedTime = doc["passedTime"] | config.passedTime;
    config.timeoutClose = doc["timeoutClose"] | config.timeoutClose;
    config.servoOpen = doc["servoOpen"] | config.servoOpen;
    config.servoClose = doc["servoClose"] | config.servoClose;
    config.mode = String((const char*)(doc["mode"] | config.mode.c_str()));
    saveConfig();
    setSmoothModeFromConfig();
    request->send(200, "application/json", "{\"status\":\"ok\"}");
    return;
  }
  request->send(400, "application/json", "{\"status\":\"no-action\"}");
}

void handleGetConfig(AsyncWebServerRequest *request) {
  DynamicJsonDocument doc(384);
  doc["distThreshold1"] = config.distThreshold1;
  doc["distThreshold2"] = config.distThreshold2;
  doc["detectTime"] = config.detectTime;
  doc["passedTime"] = config.passedTime;
  doc["timeoutClose"] = config.timeoutClose;
  doc["servoOpen"] = config.servoOpen;
  doc["servoClose"] = config.servoClose;
  doc["mode"] = config.mode;
  String out; serializeJson(doc, out);
  request->send(200, "application/json", out);
}

// ====== Setup ======
void setup() {
  Serial.begin(115200);
  Serial.println();
  Serial.println("Barrier Gate Async starting...");

  if (!LittleFS.begin()) {
    Serial.println("LittleFS begin failed!");
  }
  loadConfig();
  setSmoothModeFromConfig();

  // pins
  pinMode(LED_PIN, OUTPUT);
  pinMode(TRIG1, OUTPUT);
  pinMode(ECHO1, INPUT);
  pinMode(TRIG2, OUTPUT);
  pinMode(ECHO2, INPUT);

  // servo
  servoPos = config.servoClose;
  gateServo.attach(SERVO_PIN);
  gateServo.write(servoPos);

  // WiFi AP
  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(apIP, apIP, IPAddress(255,255,255,0));
  WiFi.softAP(ap_ssid, ap_pass);
  Serial.println("AP IP: " + WiFi.softAPIP().toString());

  // Serve static files from LittleFS (you must upload data/index.html, data/style.css, data/app.js)
  server.serveStatic("/", LittleFS, "/").setDefaultFile("index.html");

  // API endpoints
  server.on("/config.json", HTTP_GET, handleGetConfig);
  server.on("/save", HTTP_POST, handleSave, NULL, onSaveBody);

  // WebSocket
  ws.onEvent(onWsEvent);
  server.addHandler(&ws);

  server.begin();
  Serial.println("Server started");
}

// ====== broadcast ======
void broadcastStatus() {
  DynamicJsonDocument doc(256);
  doc["type"] = "status";
  doc["s1"] = readDistance(TRIG1, ECHO1);
  doc["s2"] = readDistance(TRIG2, ECHO2);
  doc["state"] = (gateState == GATE_OPEN) ? "OPEN" : "CLOSED";
  doc["servoPos"] = servoPos;
  String out; serializeJson(doc, out);
  ws.textAll(out);
}

void loop() {
  unsigned long now = millis();
  handleServoMovement();

  // read sensors (non-blocking-ish)
  long dist1 = readDistance(TRIG1, ECHO1);
  long dist2 = readDistance(TRIG2, ECHO2);

  // LED indicator (keep original behavior)
  digitalWrite(LED_PIN, (dist1 < config.distThreshold1) ? LOW : HIGH);

  // Gate logic (unchanged)
  switch (gateState) {
    case GATE_CLOSED:
      if (dist1 < config.distThreshold1) {
        if (detectStart == 0) detectStart = now;
        if (now - detectStart >= config.detectTime) {
          setGate(true);
          detectStart = 0;
        }
      } else {
        detectStart = 0;
      }
      break;
    case GATE_OPEN:
      if (dist2 < config.distThreshold2) objectPassed = true;
      if (objectPassed && dist2 >= config.distThreshold2) {
        if (passedTimeStart == 0) passedTimeStart = now;
        if (now - passedTimeStart >= config.passedTime) {
          setGate(false);
          objectPassed = false;
          passedTimeStart = 0;
        }
      } else {
        // keep passedTimeStart if counting, else reset accordingly
      }
      if (!objectPassed && (now - openTime >= config.timeoutClose)) {
        setGate(false);
      }
      break;
  }

  // broadcast periodically (same as original)
  if (now - lastBroadcast >= BROADCAST_INTERVAL) {
    lastBroadcast = now;
    broadcastStatus();
  }

  if (now - lastSensorRead >= sensorInterval) {
    lastSensorRead = now;
  }
}