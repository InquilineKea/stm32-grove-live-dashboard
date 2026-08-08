#include <Arduino.h>
#include <SoftwareSerial.h>
#include <Wire.h>

#if defined(ARDUINO_AVR_YUN)
SoftwareSerial heelight(8, 9); // ATmega32U4 software RX works on D8; D9 is unused TX
#else
SoftwareSerial heelight(6, 7); // ATmega328P: D6 receives Heelight TX; D7 is unused TX
#endif
uint32_t lastFmScan = 0;
#if defined(ARDUINO_AVR_YUN)
uint16_t piezoMinimum = 1023;
uint16_t piezoMaximum = 0;
bool buzzerOn = false;
uint32_t lastBuzzerStart = 0;
#endif

#if defined(ARDUINO_AVR_YUN)
// Grove Base Shield v2.0 (2014) routes its I2C sockets to UNO pins A4/A5.
// On a Yún/ATmega32U4, hardware Wire is on D2/D3, so drive A4/A5 here.
static const uint8_t SOFT_SDA = A4;
static const uint8_t SOFT_SCL = A5;
static void lineLow(uint8_t pin) { pinMode(pin, OUTPUT); digitalWrite(pin, LOW); }
static void lineRelease(uint8_t pin) { pinMode(pin, INPUT_PULLUP); }
static void i2cDelay() { delayMicroseconds(5); }
static bool softStart() {
  lineRelease(SOFT_SDA); lineRelease(SOFT_SCL); i2cDelay();
  if (!digitalRead(SOFT_SDA) || !digitalRead(SOFT_SCL)) return false;
  lineLow(SOFT_SDA); i2cDelay(); lineLow(SOFT_SCL); return true;
}
static void softStop() {
  lineLow(SOFT_SDA); i2cDelay(); lineRelease(SOFT_SCL); i2cDelay();
  lineRelease(SOFT_SDA); i2cDelay();
}
static bool softWrite(uint8_t value) {
  for (uint8_t mask = 0x80; mask; mask >>= 1) {
    if (value & mask) lineRelease(SOFT_SDA); else lineLow(SOFT_SDA);
    i2cDelay(); lineRelease(SOFT_SCL); i2cDelay(); lineLow(SOFT_SCL);
  }
  lineRelease(SOFT_SDA); i2cDelay(); lineRelease(SOFT_SCL); i2cDelay();
  const bool ack = !digitalRead(SOFT_SDA);
  lineLow(SOFT_SCL); return ack;
}
static bool softProbe(uint8_t address) {
  if (!softStart()) return false;
  const bool ack = softWrite(address << 1); softStop(); return ack;
}
static void softSend(uint8_t address, uint8_t control, uint8_t value) {
  if (!softStart()) return;
  softWrite(address << 1); softWrite(control); softWrite(value); softStop();
}
static void lcdCommand(uint8_t value) { softSend(0x3E, 0x80, value); delayMicroseconds(50); }
static void lcdText(const char *text) {
  while (*text) softSend(0x3E, 0x40, (uint8_t)*text++);
}
static void showCloudLcd(uint8_t count) {
  lcdCommand(0x01); delay(2); lcdCommand(0x38); lcdCommand(0x0C); lcdCommand(0x06);
  lcdCommand(0x80); lcdText("Seeeduino Cloud ");
  lcdCommand(0xC0); lcdText("I2C devices: ");
  softSend(0x3E, 0x40, '0' + min(count, (uint8_t)9));
}
static void scanCloudI2C() {
  uint8_t count = 0;
  bool lcdFound = false;
  Serial.println("=== CLOUD I2C scan (Yun D2/D3 + shield A4/A5) ===");
  for (uint8_t address = 8; address < 127; ++address) {
    Wire.beginTransmission(address);
    const uint8_t error = Wire.endTransmission();
    if (error == 0) {
      ++count;
      Serial.print("I2C_DEVICE address=0x");
      if (address < 16) Serial.print('0');
      Serial.print(address, HEX);
      Serial.print(" name=");
      if (address == 0x10 || address == 0x11 || address == 0x12)
        Serial.print("Grove I2C FM Receiver");
      else
        Serial.print("Unknown I2C module");
      Serial.println(" route=Yun-D2/D3");
    }
    if (Wire.getWireTimeoutFlag()) {
      Wire.clearWireTimeoutFlag();
      Wire.end(); Wire.begin();
      break;
    }
  }
  for (uint8_t address = 8; address < 127; ++address) {
    if (softProbe(address)) {
      ++count;
      if (address == 0x3E) lcdFound = true;
      Serial.print("I2C_DEVICE address=0x");
      if (address < 16) Serial.print('0');
      Serial.print(address, HEX);
      if (address == 0x10 || address == 0x11 || address == 0x12) {
        Serial.print(" name=Grove I2C FM Receiver");
      } else {
        Serial.print(" name=Unknown I2C module");
      }
      Serial.println(" route=Shield-A4/A5");
    }
  }
  if (!digitalRead(SOFT_SDA) || !digitalRead(SOFT_SCL))
    Serial.println("I2C_WARNING A4/A5 held low; unplug modules and reconnect one at a time");
  if (lcdFound) showCloudLcd(count);
  Serial.print("I2C_COUNT=");
  Serial.println(count);
}
#endif

static bool i2cResponds(uint8_t address) {
  Wire.beginTransmission(address);
  return Wire.endTransmission() == 0;
}

static void reportFmReceiver() {
  bool found = false;
  const uint8_t addresses[] = {0x10, 0x11, 0x12};
  for (uint8_t i = 0; i < sizeof(addresses); ++i) {
    if (i2cResponds(addresses[i])) {
      Serial.print("FM_RECEIVER detected address=0x");
      Serial.println(addresses[i], HEX);
      found = true;
    }
  }
  if (!found) Serial.println("FM_RECEIVER not detected");
}

static uint16_t averagedRead(uint8_t pin) {
  uint32_t total = 0;
  for (uint8_t i = 0; i < 32; ++i) {
    const uint16_t sample = analogRead(pin);
    total += sample;
    #if defined(ARDUINO_AVR_YUN)
    if (pin == A3) {
      piezoMinimum = min(piezoMinimum, sample);
      piezoMaximum = max(piezoMaximum, sample);
    }
    #endif
    delay(2);
  }
  return total / 32;
}

void setup() {
  Serial.begin(115200);
  heelight.begin(115200);
  Wire.begin();
  Wire.setWireTimeout(5000, true); // recover instead of freezing on a stuck Grove I2C bus
  #if defined(ARDUINO_AVR_YUN)
  lineRelease(SOFT_SDA); lineRelease(SOFT_SCL);
  for (uint8_t pin = 4; pin <= 12; ++pin) pinMode(pin, INPUT);
  pinMode(5, OUTPUT);
  digitalWrite(5, LOW); // Grove buzzer defaults safely OFF.
  #endif
  analogReference(DEFAULT);
  pinMode(LED_BUILTIN, OUTPUT);
  #if defined(ARDUINO_AVR_YUN)
  Serial.println("Seeeduino Cloud Grove I2C monitor");
  Serial.println("All Grove connections configured as I2C-only");
  #else
  Serial.println("Seeeduino Grove Air Quality + Heelight monitor");
  #endif
  Serial.println("raw=0..1023, volts assumes 5.00V logic switch");
  #if defined(ARDUINO_AVR_YUN)
  Serial.println("Air Quality assumed on A0; Heelight RX on D8");
  #else
  Serial.println("Air Quality assumed on A0; Heelight RX on D6");
  #endif
  #if defined(ARDUINO_AVR_YUN)
  scanCloudI2C();
  #else
  reportFmReceiver();
  #endif
}

void loop() {
  #if defined(ARDUINO_AVR_YUN)
  static uint32_t lastAnalogReport = 0;
  if (!buzzerOn && millis() - lastBuzzerStart >= 60000) {
    buzzerOn = true;
    lastBuzzerStart = millis();
    analogWrite(5, 30); // approximately 12% PWM for a much quieter chirp
    Serial.println("BUZZER D5=ON");
  } else if (buzzerOn && millis() - lastBuzzerStart >= 40) {
    buzzerOn = false;
    analogWrite(5, 0);
    Serial.println("BUZZER D5=OFF");
  }
  const uint16_t piezoSample = analogRead(A3);
  piezoMinimum = min(piezoMinimum, piezoSample);
  piezoMaximum = max(piezoMaximum, piezoSample);
  if (millis() - lastFmScan >= 2000) {
    lastFmScan = millis();
    scanCloudI2C();
  }
  if (millis() - lastAnalogReport >= 500) {
    lastAnalogReport = millis();
    for (uint8_t channel = 0; channel < 4; ++channel) {
      const uint16_t raw = averagedRead(A0 + channel);
      const float volts = raw * (5.0f / 1023.0f);
      Serial.print('A'); Serial.print(channel);
      Serial.print(" raw="); Serial.print(raw);
      Serial.print(" volts="); Serial.print(volts, 3);
      if (channel < 3) Serial.print(" | ");
    }
    const uint16_t air = averagedRead(A0);
    Serial.print(" | AIR_QUALITY A0="); Serial.print(air);
    Serial.print(" ("); Serial.print(air * (5.0f / 1023.0f), 3);
    Serial.println("V, qualitative trend only)");
    Serial.print("CLOUD_DIGITAL D4-D12=");
    for (uint8_t pin = 4; pin <= 12; ++pin) Serial.print(digitalRead(pin));
    Serial.println();
    Serial.print("PIEZO A3 min="); Serial.print(piezoMinimum);
    Serial.print(" max="); Serial.print(piezoMaximum);
    Serial.print(" delta="); Serial.println(piezoMaximum - piezoMinimum);
    piezoMinimum = 1023;
    piezoMaximum = 0;
  }
  delay(1);
  return;
  #endif
  if (millis() - lastFmScan >= 5000) {
    lastFmScan = millis();
    reportFmReceiver();
  }
  while (heelight.available()) {
    const uint8_t value = heelight.read();
    Serial.print("HEELIGHT byte=0x");
    if (value < 16) Serial.print('0');
    Serial.println(value, HEX);
  }

  digitalWrite(LED_BUILTIN, !digitalRead(LED_BUILTIN));
  for (uint8_t channel = 0; channel < 4; ++channel) {
    const uint16_t raw = averagedRead(A0 + channel);
    const float volts = raw * (5.0f / 1023.0f);
    const float rsOverRl = raw ? (1023.0f / raw) - 1.0f : 9999.0f;
    Serial.print('A');
    Serial.print(channel);
    Serial.print(" raw=");
    Serial.print(raw);
    Serial.print(" volts=");
    Serial.print(volts, 3);
    Serial.print(" Rs/RL=");
    Serial.print(rsOverRl, 3);
    if (channel < 3) Serial.print(" | ");
  }
  const uint16_t air = averagedRead(A0);
  Serial.print(" | AIR_QUALITY A0=");
  Serial.print(air);
  Serial.print(" (");
  Serial.print(air * (5.0f / 1023.0f), 3);
  Serial.println("V, qualitative trend only)");
  delay(500);
}
