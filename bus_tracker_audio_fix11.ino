// ================================================================
//  Bus Tracker — GPS + LCD + GPRS POST — Arduino MEGA
//
//  GPRS SIM900 → Serial1  TX=pin18, RX=pin19
//  GPS         → Serial2  TX=pin16, RX=pin17
//  LCD 20x4 I2C→ SDA=pin20, SCL=pin21
//  DFPlayer    → Serial3  TX=pin14, RX=pin15
//
//  WIRING NOTES:
//    - Put a 1K resistor in series on Serial3 TX (pin14) → DFPlayer RX
//    - Put a 100µF capacitor across DFPlayer VCC and GND
//    - Ideally power DFPlayer from a separate 3.3V/5V rail from SIM900
// ================================================================
#include <TinyGPSPlus.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>

#define gprsSerial Serial1
#define gpsSerial  Serial2
#define dfSerial   Serial3

TinyGPSPlus gps;
LiquidCrystal_I2C lcd(0x27, 20, 4);

const char APN[]      = "safaricom";
const char SERVER[]   = "ermias21.pythonanywhere.com";
const char ENDPOINT[] = "/api/location/";
const char BUS_ID[]   = "12345";

int    failCount  = 0;
double currentLat = 0.0;
double currentLon = 0.0;
float  currentSpd = 0.0;
bool   hasFix     = false;
int    lastSid    = -1;

// ================================================================
void lcdRow(uint8_t row, const char* msg) {
  lcd.setCursor(0, row);
  uint8_t i = 0;
  while (i < 20 && msg[i]) { lcd.write(msg[i]); i++; }
  while (i < 20)            { lcd.write(' ');    i++; }
}

// ================================================================
void readGPS(unsigned long ms) {
  unsigned long start = millis();
  while (millis() - start < ms)
    while (gpsSerial.available()) gps.encode(gpsSerial.read());

  if (gps.location.isValid() && gps.location.age() < 2000) {
    currentLat = gps.location.lat();
    currentLon = gps.location.lng();
    currentSpd = (float)gps.speed.kmph();
    hasFix     = true;  
  } else {
    hasFix = false;
  }
}

// ================================================================
int jsonInt(const char* json, const char* key) {
  char tok[32];
  snprintf(tok, sizeof(tok), "\"%s\":", key);
  const char* p = strstr(json, tok);
  if (!p) return -1;
  p += strlen(tok);
  while (*p == ' ') p++;
  return atoi(p);
}

float jsonFloat(const char* json, const char* key) {
  char tok[32];
  snprintf(tok, sizeof(tok), "\"%s\":", key);
  const char* p = strstr(json, tok);
  if (!p) return 0.0f;
  p += strlen(tok);
  while (*p == ' ') p++;
  return atof(p);
}

bool jsonStr(const char* json, const char* key, char* out, uint8_t outLen) {
  char tok[32];
  snprintf(tok, sizeof(tok), "\"%s\":", key);
  const char* p = strstr(json, tok);
  if (!p) { out[0] = '\0'; return false; }
  p += strlen(tok);
  while (*p == ' ') p++;
  if (*p != '"') { out[0] = '\0'; return false; }
  p++;
  uint8_t i = 0;
  while (*p && *p != '"' && i < outLen - 1) out[i++] = *p++;
  out[i] = '\0';
  return true;
}

bool extractJson(const char* raw, char* out, uint8_t outLen) {
  const char* start = strchr(raw, '{');
  if (!start) { out[0] = '\0'; return false; }
  const char* end = strrchr(raw, '}');
  if (!end || end <= start) { out[0] = '\0'; return false; }
  uint8_t len = (uint8_t)(end - start + 1);
  if (len >= outLen) len = outLen - 1;
  strncpy(out, start, len);
  out[len] = '\0';
  return true;
}

// ================================================================
void dfSendCmd(uint8_t cmd, uint8_t param1, uint8_t param2) {
  uint8_t buf[10];
  buf[0] = 0x7E;
  buf[1] = 0xFF;
  buf[2] = 0x06;
  buf[3] = cmd;
  buf[4] = 0x00;
  buf[5] = param1;
  buf[6] = param2;
  int16_t chk = -(int16_t)(buf[1]+buf[2]+buf[3]+buf[4]+buf[5]+buf[6]);
  buf[7] = (chk >> 8) & 0xFF;
  buf[8] = chk & 0xFF;
  buf[9] = 0xEF;
  dfSerial.write(buf, 10);
}

void dfSetVolume(uint8_t vol) { dfSendCmd(0x06, 0x00, vol); delay(200); }

void dfPlayTrack(uint16_t track) {
  dfSendCmd(0x03, (track >> 8) & 0xFF, track & 0xFF);
}

void dfReinit() {
  Serial.println("DFPlayer reinit...");
  dfSendCmd(0x0C, 0, 0);  // reset — chirp is harmless here, RF is already off
  delay(3000);
  dfSetVolume(27);
  delay(200);
  Serial.println("DFPlayer reinit done");
}

void dfInit() {
  dfSerial.begin(9600);
  delay(2000);
  dfReinit();
}

// ================================================================
// displayResponse: updates LCD and plays the station audio track.
// Called AFTER AT+HTTPTERM and dfReinit() so RF is fully quiet
// and DFPlayer is stable — guaranteed full audio playback.
void displayResponse(const char* json) {
  int   sid    = jsonInt(json,   "sid");
  float dist   = jsonFloat(json, "dist");
  float spd    = jsonFloat(json, "speed");
  int   etaMin = jsonInt(json,   "eta_min");

  char sname[16]; jsonStr(json, "sname",   sname, sizeof(sname));
  char eta[16];   jsonStr(json, "eta_lbl", eta,   sizeof(eta));

  Serial.print("sid=");    Serial.print(sid);
  Serial.print(" sname="); Serial.print(sname);
  Serial.print(" dist=");  Serial.print(dist);
  Serial.print(" eta=");   Serial.println(eta);

  char row[21];

  lcdRow(0, "Station:");
  snprintf(row, sizeof(row), "  %-18s", sname);
  lcdRow(1, row);

  lcdRow(2, "Station ID:");
  snprintf(row, sizeof(row), "  %-18d", sid);
  lcdRow(3, row);

  if (sid > 0) {
    Serial.print("Playing track "); Serial.println(sid);
    dfSetVolume(25);  // restore volume — no reset, no chirp
    delay(5000);       // let volume command settle
    dfPlayTrack((uint16_t)sid);
    delay(500);
    lastSid = sid;
  }
}

// ================================================================
static char _atBuf[256];

bool sendAT(const char* cmd, const char* expected = "OK",
            unsigned long timeout = 5000) {
  delay(100);
  Serial.print("[AT] "); Serial.println(cmd);
  gprsSerial.println(cmd);

  _atBuf[0] = '\0';
  uint8_t pos = 0;
  unsigned long t = millis();

  while (millis() - t < timeout) {
    while (gpsSerial.available()) gps.encode(gpsSerial.read());
    while (gprsSerial.available() && pos < sizeof(_atBuf) - 1) {
      _atBuf[pos++] = (char)gprsSerial.read();
      _atBuf[pos]   = '\0';
    }
    if (strstr(_atBuf, expected)) {
      Serial.print("[OK] "); Serial.println(_atBuf);
      return true;
    }
    if (strstr(_atBuf, "ERROR")) {
      Serial.print("[ERR] "); Serial.println(_atBuf);
      return false;
    }
  }
  Serial.print("[TIMEOUT] "); Serial.println(_atBuf);
  return false;
}

const char* sendATread(const char* cmd, unsigned long timeout = 5000) {
  delay(100);
  gprsSerial.println(cmd);
  _atBuf[0] = '\0';
  uint8_t pos = 0;
  unsigned long t = millis();
  while (millis() - t < timeout) {
    while (gpsSerial.available()) gps.encode(gpsSerial.read());
    while (gprsSerial.available() && pos < sizeof(_atBuf) - 1) {
      _atBuf[pos++] = (char)gprsSerial.read();
      _atBuf[pos]   = '\0';
    }
    if (strstr(_atBuf, "OK") || strstr(_atBuf, "ERROR")) break;
  }
  Serial.print("[READ] "); Serial.println(_atBuf);
  return _atBuf;
}

void flushGPRS() {
  delay(300);
  while (gprsSerial.available()) gprsSerial.read();
}

// ================================================================
void gprsInit() {
  delay(3000);
  for (int i = 0; i < 5; i++) { gprsSerial.println("AT"); delay(500); flushGPRS(); }
  gprsSerial.println("AT+IPR=9600"); delay(500); flushGPRS();

  sendAT("AT");
  sendAT("ATE0");
  sendAT("AT+CMEE=2");
  sendAT("AT+CPIN?");

  Serial.println("Waiting for network...");
  for (int i = 0; i < 15; i++) {
    const char* r = sendATread("AT+CREG?");
    if (strstr(r, ",1") || strstr(r, ",5")) { Serial.println("Network registered."); break; }
    delay(2000);
  }

  sendAT("AT+CSQ");
  gprsSerial.println("AT+SAPBR=0,1"); delay(3000); flushGPRS();
  sendAT("AT+SAPBR=3,1,\"Contype\",\"GPRS\"", "OK", 8000);
  sendAT("AT+SAPBR=3,1,\"APN\",\"safaricom\"",  "OK", 8000);
  sendAT("AT+SAPBR=3,1,\"USER\",\"\"",           "OK", 8000);
  sendAT("AT+SAPBR=3,1,\"PWD\",\"\"",            "OK", 8000);
  sendAT("AT+SAPBR=1,1", "OK", 20000);
  sendAT("AT+SAPBR=2,1");
  gprsSerial.println("AT+HTTPTERM"); delay(1000); flushGPRS();
  Serial.println("=== GPRS Ready ===");
}

// ================================================================
void moduleReset() {
  Serial.println("=== SIM900 Soft Reset ===");
  flushGPRS();
  gprsSerial.println("AT+CFUN=1,1");
  delay(8000); flushGPRS();

  unsigned long t = millis();
  while (millis() - t < 15000) {
    if (gprsSerial.available()) {
      char line[32]; uint8_t i = 0;
      while (gprsSerial.available() && i < 31) {
        char c = gprsSerial.read();
        if (c == '\n') break;
        line[i++] = c;
      }
      line[i] = '\0';
      Serial.print("[SIM900] "); Serial.println(line);
      if (strstr(line, "RDY")) break;
    }
  }

  delay(2000); flushGPRS();
  sendAT("AT"); sendAT("ATE0");

  for (int i = 0; i < 20; i++) {
    const char* r = sendATread("AT+CREG?");
    if (strstr(r, ",1") || strstr(r, ",5")) { Serial.println("Network registered."); break; }
    delay(2000);
  }

  gprsSerial.println("AT+SAPBR=0,1"); delay(3000); flushGPRS();
  sendAT("AT+SAPBR=3,1,\"Contype\",\"GPRS\"", "OK", 8000);
  sendAT("AT+SAPBR=3,1,\"APN\",\"safaricom\"",  "OK", 8000);
  sendAT("AT+SAPBR=3,1,\"USER\",\"\"",           "OK", 8000);
  sendAT("AT+SAPBR=3,1,\"PWD\",\"\"",            "OK", 8000);
  sendAT("AT+SAPBR=1,1", "OK", 20000);
  sendAT("AT+SAPBR=2,1");
  gprsSerial.println("AT+HTTPTERM"); delay(1000); flushGPRS();
  failCount = 0;

  // RF is now quiet after full modem reset — safe to reinit DFPlayer
  dfReinit();

  Serial.println("=== Reset Complete ===");
}

// ================================================================
bool doPost() {
  char latStr[16], lonStr[16], spdStr[10];
  dtostrf(currentLat, 0, 6, latStr);
  dtostrf(currentLon, 0, 6, lonStr);
  dtostrf(currentSpd, 0, 1, spdStr);

  char body[120];
  snprintf(body, sizeof(body), "bus_id=%s&lat=%s&lon=%s&speed=%s",
           BUS_ID, latStr, lonStr, spdStr);

  char url[96];
  snprintf(url, sizeof(url), "http://%s%s", SERVER, ENDPOINT);

  Serial.print("[POST DATA] "); Serial.println(body);
  Serial.print("[URL] ");       Serial.println(url);

  gprsSerial.println("AT+HTTPTERM"); delay(1000); flushGPRS();
  if (!sendAT("AT+HTTPINIT", "OK", 8000)) {
    dfReinit();   // RF quiet after failed init — reinit DFPlayer anyway
    return false;
  }

  sendAT("AT+HTTPPARA=\"CID\",1");
  char urlCmd[128];
  snprintf(urlCmd, sizeof(urlCmd), "AT+HTTPPARA=\"URL\",\"%s\"", url);
  sendAT(urlCmd);
  sendAT("AT+HTTPPARA=\"CONTENT\",\"application/x-www-form-urlencoded\"");

  char dataCmd[48];
  snprintf(dataCmd, sizeof(dataCmd), "AT+HTTPDATA=%d,5000", (int)strlen(body));
  gprsSerial.println(dataCmd);

  _atBuf[0] = '\0';
  uint8_t pos = 0;
  unsigned long t = millis();
  bool gotDL = false;
  while (millis() - t < 8000) {
    while (gprsSerial.available() && pos < sizeof(_atBuf) - 1) {
      _atBuf[pos++] = (char)gprsSerial.read();
      _atBuf[pos]   = '\0';
    }
    if (strstr(_atBuf, "DOWNLOAD")) { gotDL = true; break; }
  }f
  if (!gotDL) {
    Serial.println("[ERR] No DOWNLOAD prompt");
    sendAT("AT+HTTPTERM");
    dfReinit();   // RF quiet — reinit DFPlayer before next cycle
    return false;
  }

  gprsSerial.print(body);
  delay(2000);

  gprsSerial.println("AT+HTTPACTION=1");
  _atBuf[0] = '\0'; pos = 0; t = millis();
  while (millis() - t < 40000) {
    while (gpsSerial.available()) gps.encode(gpsSerial.read());
    while (gprsSerial.available() && pos < sizeof(_atBuf) - 1) {
      _atBuf[pos++] = (char)gprsSerial.read();
      _atBuf[pos]   = '\0';
    }
    const char* urc = strstr(_atBuf, "+HTTPACTION:");
    if (urc) { const char* c1 = strchr(urc, ','); if (c1 && strchr(c1+1, ',')) break; }
  }
  Serial.print("[HTTP action] "); Serial.println(_atBuf);
  bool success = (strstr(_atBuf, ",200,") != NULL);

  delay(1500); flushGPRS();

  gprsSerial.println("AT+HTTPREAD");
  static char serverResp[256];
  serverResp[0] = '\0'; pos = 0; t = millis();
  while (millis() - t < 10000) {
    while (gprsSerial.available() && pos < sizeof(serverResp) - 1) {
      serverResp[pos++] = (char)gprsSerial.read();
      serverResp[pos]   = '\0';
    }
    if (strstr(serverResp, "\nOK")) break;
  }
  Serial.println("---- Server response ----");
  Serial.println(serverResp);
  Serial.println("-------------------------");

  static char jsonBuf[200];
  bool hasJson = extractJson(serverResp, jsonBuf, sizeof(jsonBuf));

  // ---------------------------------------------------------------
  // CRITICAL ORDER — do NOT change this sequence:
  //   1. AT+HTTPTERM  → closes HTTP session, RF goes silent
  //   2. dfReinit()   → resets DFPlayer cleanly with no RF interference
  //   3. displayResponse() → dfPlayTrack() fires into complete silence
  //   4. loop() 14s wait → full audio plays completely undisturbed
  //
  // Old (broken) order was: displayResponse → HTTPTERM → RF noise → dfReinit
  // That killed the track immediately after it started (the "bip" symptom).
  // ---------------------------------------------------------------
  sendAT("AT+HTTPTERM");   // step 1: RF now quiet
  dfReinit();              // step 2: DFPlayer stable, volume restored

  if (success && hasJson && strstr(jsonBuf, "sid")) {
    displayResponse(jsonBuf);   // step 3: plays into silence — full audio
  }

  return success && hasJson && strstr(jsonBuf, "sid");
}

// ================================================================
void setup() {
  Serial.begin(9600);
  gprsSerial.begin(9600);
  gpsSerial.begin(9600);

  Wire.begin();
  lcd.init();
  lcd.backlight();
  lcd.clear();

  lcdRow(0, "Bus System Started ");
  lcdRow(1, "                    ");
  lcdRow(2, "                    ");
  lcdRow(3, "                    ");

  Serial.println("=== Bus Tracker (Mega) ===");
  delay(5000);
  flushGPRS();
  gprsInit();
  dfInit();

  Serial.println("Waiting for GPS fix...");
  unsigned long gpsWait = millis();
  while (millis() - gpsWait < 60000) {
    readGPS(1000);
    if (hasFix) { Serial.println("GPS fix acquired!"); break; }
    Serial.print("Sats: "); Serial.println(gps.satellites.value());
  }
}

// ================================================================
void loop() {
  readGPS(1000);

  if (hasFix) {
    Serial.print("lat="); Serial.print(currentLat, 6);
    Serial.print(" lon="); Serial.print(currentLon, 6);
    Serial.print(" spd="); Serial.println(currentSpd);

    bool ok = doPost();

    if (ok) {
      Serial.println(">>> POST SUCCESS <<<");
      failCount = 0;
    } else {
      Serial.print(">>> POST FAILED #"); Serial.println(++failCount);
      if (failCount >= 2) moduleReset();
    }
  } else {
    Serial.print("No GPS fix - sats: "); Serial.println(gps.satellites.value());
  }

  // 14-second quiet window — this is when the audio plays fully
  unsigned long waitStart = millis();
  while (millis() - waitStart < 14000) {
    while (gpsSerial.available()) gps.encode(gpsSerial.read());
    delay(10);
  }
}
