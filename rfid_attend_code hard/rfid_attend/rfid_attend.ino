#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <Keypad.h>
#include <SPI.h>
#include <MFRC522.h>
#include <WiFi.h>
#include <FirebaseESP32.h>
#include <time.h>

// ==========================
// RANDOM OBFUSCATION FUNCTION
// ==========================

const char randomChars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz!@#$%^&*";

// This function obfuscates a string by adding a random character and a random digit after each original character
String encryptDataWithRandom(String input) {
  String encrypted = "";
  randomSeed(esp_random()); // Initialize RNG using ESP32 hardware random

  for (int i = 0; i < input.length(); i++) {
    char original = input[i];
    char randChar = randomChars[random(0, sizeof(randomChars) - 1)]; // Random letter/special char
    char randNum  = char('0' + random(0, 10));                        // Random digit 0-9

    encrypted += original;  // Original character
    encrypted += randChar;  // Random character
    encrypted += randNum;   // Random number
  }

  return encrypted;
}

// ==========================
// LCD
// ==========================
LiquidCrystal_I2C lcd(0x27, 16, 2);

// ==========================
// BUZZER
// ==========================
#define BUZZER_PIN 4

// ==========================
// RFID
// ==========================
#define SS_PIN  16
#define RST_PIN 19
MFRC522 rfid(SS_PIN, RST_PIN);

// ==========================
// KEYPAD
// ==========================
const byte ROWS = 4;
const byte COLS = 4;
char keys[ROWS][COLS] = {
  {'1','2','3','A'},
  {'4','5','6','B'},
  {'7','8','9','C'},
  {'*','0','#','D'}
};
byte rowPins[ROWS] = {32,33,25,26};
byte colPins[COLS] = {27,13,14,21};
Keypad keypad = Keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);
String keypadInput = "";

// ==========================
// WIFI & FIREBASE
// ==========================
#define WIFI_SSID "WE7E01F"
#define WIFI_PASSWORD "kb223072"
#define FIREBASE_EMAIL "rfid.attend@ahmed.mo"
#define FIREBASE_PASSWORD "123456"
#define API_KEY "AIzaSyDYGIMEPbxSsHuKAxIhPPH4K7m2lTVR6e4"
#define DATABASE_URL "https://rfid-attend-default-rtdb.firebaseio.com"

FirebaseData fbdo;
FirebaseAuth auth;
FirebaseConfig config;

// ==========================
// TIMING / ACTION CONTROL
// ==========================
unsigned long actionStartTime = 0;
bool actionRunning = false;
bool buzzerOn = false;

// ==========================
// WIFI / FIREBASE RECONNECT
// ==========================
unsigned long lastWiFiCheck = 0;
unsigned long lastFirebaseCheck = 0;
const unsigned long WIFI_RETRY_INTERVAL = 5000;
const unsigned long FIREBASE_RETRY_INTERVAL = 7000;

// ==========================
// UI ACTIONS
// ==========================
void successAction() {
  actionRunning = true;
  actionStartTime = millis();
  buzzerOn = true;
  lcd.clear();
  lcd.print("ACCESS GRANTED");
  digitalWrite(BUZZER_PIN, HIGH);
}

void deniedAction(String msg) {
  actionRunning = true;
  actionStartTime = millis();
  buzzerOn = false;
  lcd.clear();
  lcd.print(msg);
}

// ==========================
// HANDLE TIMED ACTIONS
// ==========================
void handleActions() {
  if (!actionRunning) return;
  unsigned long now = millis();

  // Turn buzzer off after 0.5 sec
  if (buzzerOn && now - actionStartTime >= 500) {
    digitalWrite(BUZZER_PIN, LOW);
    buzzerOn = false;
  }

  // Reset LCD after 1.5 sec
  if (now - actionStartTime >= 1500) {
    lcd.clear();
    lcd.print("Scan Card");
    actionRunning = false;
  }
}

// ==========================
// UTILS
// ==========================
String getUIDString() {
  String uid = "";
  for (byte i = 0; i < rfid.uid.size; i++) {
    if (rfid.uid.uidByte[i] < 0x10) uid += "0";
    uid += String(rfid.uid.uidByte[i], HEX);
  }
  uid.toUpperCase();
  return uid;
}

String getTimeString() {
  time_t now;
  time(&now);
  struct tm timeinfo;
  localtime_r(&now, &timeinfo);
  char buf[25];
  strftime(buf, sizeof(buf), " %H:%M:%S %Y-%m-%d", &timeinfo);
  return String(buf);
}

String getCurrentSessionID() {
  if (!Firebase.getString(fbdo, "/current_session/session_id")) return "";
  return fbdo.stringData();
}

String getCurrentWeek() {
  if (!Firebase.getString(fbdo, "/current_session/number_of_week")) return "";
  return fbdo.stringData();
}

// ==========================
// SAVE ATTENDANCE WITH RANDOM OBFUSCATION
// ==========================
void saveAttendance(String uidOrID, String sessionID) {
  String weekNo = getCurrentWeek();
  if (weekNo == "") {
    deniedAction("NO WEEK SET");
    Serial.println("Week number not found");
    return;
  }

  String namePath = "/root/student/" + uidOrID + "/name";
  String idPath   = "/root/student/" + uidOrID + "/id";

  FirebaseJson json;
  if (!Firebase.getString(fbdo, namePath) || !Firebase.getString(fbdo, idPath)) {
    deniedAction("UNKNOWN ID");
    Serial.println("Student data not found");
    return;
  }

  // ===== get + obfuscate =====
  Firebase.getString(fbdo, idPath);
  String encID = encryptDataWithRandom(fbdo.stringData());

  Firebase.getString(fbdo, namePath);
  String encName = encryptDataWithRandom(fbdo.stringData());

  String encTime = encryptDataWithRandom(getTimeString());
  String encWeek = encryptDataWithRandom(weekNo);

  // ===== save obfuscated data =====
  json.set("id", encID);
  json.set("name", encName);
  json.set("time", encTime);
  json.set("week", encWeek);

  String path = "/root/attendance/" + sessionID + "/" + uidOrID;
  Firebase.setJSON(fbdo, path, json);

  Serial.println("Attendance saved with week number");
  successAction();
}

// ==========================
// WIFI / FIREBASE RECONNECT FUNCTIONS
// ==========================
void checkWiFiReconnect() {
  if (WiFi.status() == WL_CONNECTED) return;
  unsigned long now = millis();
  if (now - lastWiFiCheck < WIFI_RETRY_INTERVAL) return;
  lastWiFiCheck = now;
  Serial.println("WiFi disconnected... Reconnecting");
  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}

void checkFirebaseReconnect() {
  if (Firebase.ready()) return;
  unsigned long now = millis();
  if (now - lastFirebaseCheck < FIREBASE_RETRY_INTERVAL) return;
  lastFirebaseCheck = now;
  Serial.println("Firebase disconnected... Reconnecting");
  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);
}

// ==========================
// SETUP
// ==========================
void setup() {
  Serial.begin(115200);

  // Buzzer setup
  pinMode(BUZZER_PIN, OUTPUT);

  // LCD setup
  Wire.begin(23, 22);
  lcd.init();
  lcd.backlight();
  delay(2000);
  lcd.print("ATTENDENC SYSTEM");
  lcd.setCursor(0, 1);
  lcd.print("   LOADING...");
  delay(2000);

  // RFID SPI setup
  SPI.begin(17, 18, 5, 16);
  rfid.PCD_Init();

  // Connect WiFi
  Serial.print("Connecting to WiFi");
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) { delay(300); Serial.print("."); }
  Serial.println("\nWiFi CONNECTED");

  // NTP Time
  configTime(2 * 3600, 0, "pool.ntp.org");

  // Firebase Auth
  Serial.print("Connecting to Firebase...");
  config.api_key = API_KEY;
  config.database_url = DATABASE_URL;
  auth.user.email = FIREBASE_EMAIL;
  auth.user.password = FIREBASE_PASSWORD;
  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);
  Serial.println(" DONE");

  lcd.clear();
  lcd.print("HELLO, I'M READY");
  delay(1500);
  lcd.clear();
  lcd.print("STATUS LOADING...");
}

// ==========================
// LOOP
// ==========================
void loop() {
  checkWiFiReconnect();
  checkFirebaseReconnect();
  handleActions();

  // ------------------------
  // SYSTEM STATUS
  // ------------------------
  bool systemStatus = false;
  if (Firebase.getBool(fbdo, "/current_session/status")) systemStatus = fbdo.boolData();
  static bool lastStatus = false;
  if (systemStatus != lastStatus && !actionRunning) {
    lcd.clear();
    lcd.print(systemStatus ? "SYSTEM OPEN" : "SYSTEM CLOSED");
    Serial.println(systemStatus ? "System Open" : "System Closed");
    lastStatus = systemStatus;
  }
  if (!systemStatus) return;

  // ------------------------
  // SESSION CHECK
  // ------------------------
  String sessionID = getCurrentSessionID();
  static bool lastSessionExists = false;
  if (sessionID == "") {
    if (!lastSessionExists) { 
      lcd.setCursor(0, 1);
      lcd.print("NO SESSION ACTIVE");
      Serial.println("No active session");
      lastSessionExists = true;
    }
    return;
  } else {
    if (lastSessionExists) {
      lastSessionExists = false;
      lcd.clear();
      lcd.print("Scan Card...");
    }
  }

  // ------------------------
  // WEEK CHECK
  // ------------------------
  String weekNo = getCurrentWeek();
  static bool lastWeekExists = false;
  if (weekNo == "") {
    if (!lastWeekExists) {
        lcd.setCursor(0, 1);
        lcd.print("NO WEEK SET");
        Serial.println("Week number not set in current session");
        lastWeekExists = true; 
    }
    return; 
  } else {
    if (lastWeekExists) {
        lastWeekExists = false; 
        lcd.clear();
        lcd.print("Scan Card...");
    }
  }

  // ------------------------
  // RFID ATTENDANCE
  // ------------------------
  if (!actionRunning && rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial()) {
    String uid = getUIDString();
    Serial.println("Card UID: " + uid);

    String path = "/root/attendance/" + sessionID + "/" + uid;
    if (Firebase.getJSON(fbdo, path)) {
      Serial.println("Already registered");
      deniedAction("ALREADY REG...");
    } else {
      saveAttendance(uid, sessionID);
    }

    rfid.PICC_HaltA();
    rfid.PCD_StopCrypto1();
  }

  // ------------------------
  // KEYPAD ATTENDANCE
  // ------------------------
  static bool enteringUID = false;
  char key = keypad.getKey();
  if (key) {
    if (key == '*') { // Start input
        enteringUID = true;
        keypadInput = "";
        lcd.clear();
        lcd.print("Enter UID:");
    } 
    else if (key == '#' && enteringUID) { // End input → process
        enteringUID = false;
        String enteredUID = keypadInput;
        keypadInput = "";

        if (sessionID == "") {
            deniedAction("NO SESSION");
            Serial.println("No active session");
        } else {
            String path = "/root/attendance/" + sessionID + "/" + enteredUID;
            if (Firebase.getJSON(fbdo, path)) {
                deniedAction("ALREADY REG...");
                Serial.println("Attendance already registered for " + enteredUID);
            } else {
                saveAttendance(enteredUID, sessionID);
            }
        }
    } 
    else if (enteringUID) { // Input in progress → display
        keypadInput += key;
        lcd.setCursor(0, 1);
        lcd.print("                "); // Clear line
        lcd.setCursor(0, 1);
        lcd.print(keypadInput);
    }
  }
}
