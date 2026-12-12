#include <Arduino.h>
#include <Wire.h>
#include <U8g2lib.h>

constexpr int GREEN = 10, RED = 11, BUZZ = 13;
constexpr int OLED_SDA = 8, OLED_SCL = 9;
constexpr int TRIG = 4, ECHO = 5;
constexpr int MIN_TEST_CM = 2, MAX_TEST_CM = 5;
constexpr uint8_t OLED_ADDRESS = 0x3C;

// Select the exact controller and resolution printed on your module.
U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE, OLED_SCL, OLED_SDA);
// U8G2_SH1106_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE, OLED_SCL, OLED_SDA);
// U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE, OLED_SCL, OLED_SDA);

uint32_t lastPermission, lastRange, alarmAt, lastPoll, lastPanel;
int distanceCm = -1;
bool green = false, buzzerActive = false, hasDisplay = false, offline = true;
String command, screen;
bool distanceTest = false, rangeArmed = false;
bool overflow = false;

void showScreen(const String &lines) {
  if (!hasDisplay || screen == lines) return;
  screen = lines;
  oled.clearBuffer();
  oled.setFont(u8g2_font_5x7_tr);
  int start = 0;
  const int lineHeight = oled.getDisplayHeight() / 4;
  for (int row = 0; row < 4 && start < lines.length(); ++row) {
    int end = lines.indexOf('|', start);
    if (end < 0) end = lines.length();
    String line = lines.substring(start, min(end, start + 25));
    int y = row * lineHeight;
    if (line.startsWith("[ ] ") || line.startsWith("[x] ") || line.startsWith(">[ ]")) {
      if (line[0]=='>') oled.drawTriangle(0,y,0,y+6,4,y+3);
      oled.drawFrame(7,y,9,8);
      if (line[1]=='x') {
        oled.drawLine(8,y+3,10,y+5);
        oled.drawLine(10,y+5,14,y+1);
      }
      oled.drawStr(20,y+7,line.c_str()+4);
    } else oled.drawStr(0,y+7,line.c_str());
    start = end + 1;
  }
  oled.sendBuffer();
}

const char* const regions[][6] = {
 {"BURUN","Radom","On cam ve silecekler","Pitot, statik ve AOA","Burun takimi, isiklar"},
 {"SOL KANAT + MOTOR","Hucum kenari, slatlar","Yuzeyler ve yakit","Isiklar, statik uclar","Hava girisi ve fan","Mandal ve tahliyeler"},
 {"SOL TAKIM + GOVDE","Lastikler ve frenler","Sizinti kontrolu","Servis, kargo kapisi"},
 {"KUYRUK + APU","Stabilizeler","Dumenler, statik uc","APU giris ve egzoz"},
 {"SAG TARAF","Sag govde ve kapilar","Sag ana inis takimi","Sag kanat yuzeyleri","Yakit, isik, statik","Sag motor"}
};
uint32_t previewAt = 0;
int previewRegion = 0, previewFirst = 1;
void previewList(uint32_t now) {
  if (!hasDisplay || (previewAt && now - previewAt < 4500)) return;
  previewAt = now;
  const auto &r = regions[previewRegion];
  String lines = String("DEMO ") + r[0];
  for (int i=0; i<3 && previewFirst<6 && r[previewFirst]; ++i) {
    lines += "|[ ] ";
    lines += r[previewFirst++];
  }
  if (previewFirst >= 6 || !r[previewFirst]) {
    previewFirst = 1;
    previewRegion = (previewRegion+1)%5;
  }
  showScreen(lines);
}
struct TestFilter {
  int samples[5] = {};
  int count = 0, index = 0;
  bool active = false, pending = false;
  uint32_t since = 0, last = 0;
  void update(int cm, uint32_t now) {
    if (cm < 2 || cm > 400 || now - last > 250) {
      count = index = 0;
      active = pending = false;
    }
    last = now;
    if (cm < 2 || cm > 400) return;
    samples[index] = cm;
    index = (index + 1) % 5;
    if (count < 5) ++count;
    if (count < 5) return;
    int sorted[5];
    for (int i = 0; i < 5; ++i) {
      int j = i;
      while (j && sorted[j-1] > samples[i]) {
        sorted[j] = sorted[j-1];
        --j;
      }
      sorted[j] = samples[i];
    }
    const int margin = active ? 1 : 0;
    bool desired = sorted[2] >= MIN_TEST_CM - margin && sorted[2] <= MAX_TEST_CM + margin;
    if (desired == active) pending = false;
    else if (!pending) { pending = true; since = now; }
    else if (now - since >= 500) { active = desired; pending = false; }
  }
} testFilter;

void readRange() {
  if (millis() - lastPoll < 80) return;
  lastPoll = millis();
  digitalWrite(TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG, LOW);
  unsigned long echo = pulseIn(ECHO, HIGH, 30000);
  int cm = (echo + 29) / 58;
  distanceCm = cm >= 2 && cm <= 400 ? cm : -1;
  lastRange = millis();
  testFilter.update(distanceCm, lastRange);
}

bool audioReady = false;
void setBuzzerHz(uint32_t hz) {
  static uint32_t previous = 0;
  if (!audioReady || hz == previous) return;
  if (hz == 0) ledcWrite(BUZZ, 0);
  else ledcWriteTone(BUZZ, hz);
  previous = hz;
}

void handleCommand() {
  if (command == "?") {
    if (distanceTest) Serial.println(testFilter.active && distanceCm > 0 ? "#G" : "#R");
    Serial.printf("@%d\n", distanceCm);
  } else if (command == "I") {
    Serial.printf("OLED=%s;CM=%d\n", hasDisplay ? "OK" : "NO_ACK", distanceCm);
  } else if (command == "T") {
    distanceTest = true;
  } else if (command == "N") {
    distanceTest = false;
    green = false;
  } else if (command == "G" && !buzzerActive) {
    lastPermission = millis();
    green = distanceCm > 0;
  } else if (command == "R" || command == "B") {
    green = false;
    if (command == "B") {
      buzzerActive = true;
      alarmAt = millis();
      Serial.println(audioReady ? "#BUZZ13" : "#BUZZERR");
    }
  } else if (command.startsWith("D:")) {
    previewAt = 0;
    offline = false;
    lastPanel = millis();
    if (!distanceTest) showScreen(command.substring(2));
  }
}

bool targetChirp(bool atTarget, bool allowed, uint32_t now) {
  static bool latched = false, sounding = false;
  static uint32_t started = 0;
  if (!atTarget) latched = false;
  if (!atTarget || !allowed) sounding = false;
  else if (!latched) {
    latched = true;
    sounding = true;
    started = now;
  }
  if (now - started >= 150) sounding = false;
  return sounding;
}

void setup() {
  Serial.begin(921600);
  pinMode(RED, OUTPUT);
  pinMode(GREEN, OUTPUT);
  pinMode(BUZZ, OUTPUT);
  digitalWrite(RED, HIGH);
  digitalWrite(GREEN, LOW);
  digitalWrite(BUZZ, LOW);
  audioReady = ledcAttach(BUZZ, 2000, 10);
  for (int i=0; i<2; ++i) {
    setBuzzerHz(i == 0 ? 1500 : 2500);
    delay(200);
    setBuzzerHz(0);
    delay(180);
  }

  pinMode(TRIG, OUTPUT);
  digitalWrite(TRIG, LOW);
  pinMode(ECHO, INPUT);

  Wire.begin(OLED_SDA, OLED_SCL);
  Wire.beginTransmission(OLED_ADDRESS);
  hasDisplay = Wire.endTransmission() == 0;
  if (hasDisplay) {
    oled.setI2CAddress(OLED_ADDRESS << 1);
    oled.begin();
    oled.setPowerSave(0);
  }
}

void loop() {
  readRange();
  uint32_t now = millis();
  if (now - lastRange > 250) distanceCm = -1;

  while (Serial.available()) {
    char value = Serial.read();
    if (value == '\n') {
      if (!overflow) handleCommand();
      command = "";
      overflow = false;
    } else if (value != '\r' && !overflow) {
      if (command.length() < 110) command += value;
      else overflow = true;
    }
  }

  now = millis();
  if (now - lastPermission > 900 || distanceCm < 0) green = false;
  if (now - alarmAt > 600) buzzerActive = false;
  if (!offline && now - lastPanel > 1500) {
    offline = true;
    distanceTest = false;
    green = false;
  }

  const bool sensorMode = offline || distanceTest;
  const bool withinLimit = distanceCm > 0 && testFilter.active;
  const bool greenLed = sensorMode ? withinLimit : green;
  digitalWrite(RED, !greenLed);
  digitalWrite(GREEN, greenLed);
  if (!sensorMode) rangeArmed = false;
  else if (greenLed) rangeArmed = true;
  const bool alarm = buzzerActive || (sensorMode && rangeArmed && !greenLed);
  const bool chirp = targetChirp(withinLimit, greenLed && !alarm && !sensorMode, now);
  setBuzzerHz(alarm ? 2000 : (chirp ? 3000 : 0));

  if (offline && !distanceTest) previewList(now);
  static bool asleep = false;
  if (hasDisplay && asleep != distanceTest) {
    asleep = distanceTest;
    oled.setPowerSave(asleep ? 1 : 0);
  }
  delay(2);
}