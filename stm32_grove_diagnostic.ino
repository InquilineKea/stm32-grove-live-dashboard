#include <Arduino.h>
#include <Wire.h>
#include <rgb_lcd.h>

rgb_lcd lcd;
uint8_t sensorAddress = 0;
float minimumTemp = 10000.0f;
float maximumTemp = -10000.0f;
uint8_t i2cDevices[24];
uint8_t i2cDeviceCount = 0;
uint32_t lastScan = 0;
uint32_t lastReport = 0;
float hot = 0.0f;
float ambient = 0.0f;
bool temperatureValid = false;
bool electromagnetOn = false;
uint8_t electromagnetTransitions = 0;
uint32_t nextElectromagnetTransition = 8000;

static bool responds(uint8_t address) {
  Wire.beginTransmission(address);
  return Wire.endTransmission() == 0;
}

static const char *deviceName(uint8_t address) {
  switch (address) {
    case 0x03: return "5-Way Switch";
    case 0x24: return "Grove NFC";
    case 0x30: return "LCD RGB V5";
    case 0x3E: return "LCD Text";
    case 0x60: return "MCP9600";
    case 0x62: return "LCD RGB V4";
    case 0x67: return "MCP9600 alt";
    default: return "Unknown I2C";
  }
}

static void scanI2C() {
  Wire.end();
  delay(5);
  Wire.begin();
  Wire.setClock(100000);
  i2cDeviceCount = 0;
  Serial.println("=== I2C scan ===");
  // Scan normal 7-bit addresses only. Address 0x03 is reserved by I2C and
  // probing it destabilizes MCP9600 register reads on this shared bus.
  for (uint8_t address = 8; address < 127; ++address) {
    if (responds(address)) {
      if (i2cDeviceCount < sizeof(i2cDevices)) {
        i2cDevices[i2cDeviceCount++] = address;
      }
      Serial.print("0x");
      if (address < 16) Serial.print('0');
      Serial.print(address, HEX);
      Serial.print(" ");
      Serial.println(deviceName(address));
    }
  }
  Serial.print("I2C devices: ");
  Serial.println(i2cDeviceCount);

  // Restore a clean controller state and sensor configuration after probing.
  Wire.end();
  delay(5);
  Wire.begin();
  Wire.setClock(100000);
  sensorAddress = 0;
  configureSensor();
}

// A STOP between register selection and reading avoids a repeated-start
// compatibility problem between the older Seeed driver and STM32 Wire.
static bool readRegister16(uint8_t reg, int16_t &value) {
  Wire.beginTransmission(sensorAddress);
  Wire.write(reg);
  if (Wire.endTransmission(true) != 0) return false;
  delayMicroseconds(200);
  if (Wire.requestFrom(sensorAddress, (uint8_t)2) != 2) return false;
  value = (int16_t)(((uint16_t)Wire.read() << 8) | Wire.read());
  return true;
}

static bool writeRegister8(uint8_t reg, uint8_t value) {
  Wire.beginTransmission(sensorAddress);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission(true) == 0;
}

static void setTemperatureColor(float celsius) {
  if (celsius < 10.0f) {
    lcd.setRGB(0, 60, 255);       // cold: blue
  } else if (celsius < 30.0f) {
    lcd.setRGB(0, 220, 80);       // comfortable: green
  } else if (celsius < 60.0f) {
    lcd.setRGB(255, 150, 0);      // warm: orange
  } else {
    lcd.setRGB(255, 0, 20);       // hot: red
  }
}

static void configureSensor() {
  if (responds(0x60)) {
    sensorAddress = 0x60;
  } else if (responds(0x67)) {
    sensorAddress = 0x67;
  }

  if (!sensorAddress) return;
  writeRegister8(0x05, 0x04); // K-type, medium digital filter
  writeRegister8(0x06, 0x40); // 14-bit ADC, normal operation
}

void setup() {
  Serial.begin(115200);
  Wire.begin();
  Wire.setClock(100000);
  lcd.begin(16, 2);
  lcd.setRGB(40, 0, 120);
  lcd.clear();
  lcd.print("Thermocouple");
  lcd.setCursor(0, 1);
  lcd.print("detecting...");
  configureSensor();
  for (uint8_t pin = D2; pin <= D8; ++pin) pinMode(pin, INPUT);
  pinMode(D4, OUTPUT);
  digitalWrite(D4, LOW); // Grove electromagnet defaults safely OFF.
  scanI2C();
  lastScan = millis();
  delay(1000);
}

void loop() {
  // One controlled boot test: three 250 ms pulses, then remain OFF.
  if (electromagnetTransitions < 6 && millis() >= nextElectromagnetTransition) {
    electromagnetOn = !electromagnetOn;
    digitalWrite(D4, electromagnetOn ? HIGH : LOW);
    Serial.print("ELECTROMAGNET D4=");
    Serial.println(electromagnetOn ? "ON" : "OFF");
    ++electromagnetTransitions;
    nextElectromagnetTransition = millis() + (electromagnetOn ? 250 : 750);
  }
  if (millis() - lastScan >= 10000) {
    scanI2C();
    lastScan = millis();
  }

  if (sensorAddress) {
    int16_t hotRaw = 0;
    int16_t ambientRaw = 0;
    temperatureValid = readRegister16(0x00, hotRaw) &&
                       readRegister16(0x02, ambientRaw);
    if (temperatureValid) {
      hot = hotRaw / 16.0f;
      ambient = ambientRaw / 16.0f;
      minimumTemp = min(minimumTemp, hot);
      maximumTemp = max(maximumTemp, hot);
      setTemperatureColor(hot);
    }
  }

  const uint8_t fixedPages = 5;
  const uint8_t totalPages = fixedPages + i2cDeviceCount;
  const uint8_t page = (millis() / 2500) % max((uint8_t)1, totalPages);
  lcd.setCursor(0, 0);
  if (page == 0) {
    lcd.print("Probe "); lcd.print(hot, 1); lcd.write((uint8_t)223); lcd.print("C   ");
    lcd.setCursor(0, 1);
    lcd.print("Air   "); lcd.print(ambient, 1); lcd.write((uint8_t)223); lcd.print("C   ");
  } else if (page == 1) {
    lcd.print("Min "); lcd.print(minimumTemp, 1); lcd.write((uint8_t)223); lcd.print("C    ");
    lcd.setCursor(0, 1);
    lcd.print("Max "); lcd.print(maximumTemp, 1); lcd.write((uint8_t)223); lcd.print("C    ");
  } else if (page == 2) {
    lcd.print("A0 "); lcd.print(analogRead(A0)); lcd.print(" A1 "); lcd.print(analogRead(A1)); lcd.print("  ");
    lcd.setCursor(0, 1); lcd.print("Analog inputs   ");
  } else if (page == 3) {
    lcd.print("A2 "); lcd.print(analogRead(A2)); lcd.print(" A3 "); lcd.print(analogRead(A3)); lcd.print("  ");
    lcd.setCursor(0, 1); lcd.print("Analog inputs   ");
  } else if (page == 4) {
    lcd.print("D2-8 ");
    for (uint8_t pin = D2; pin <= D8; ++pin) lcd.print(digitalRead(pin));
    lcd.print("   ");
    lcd.setCursor(0, 1); lcd.print("Digital inputs  ");
  } else {
    const uint8_t address = i2cDevices[page - fixedPages];
    lcd.print("I2C 0x"); if (address < 16) lcd.print('0'); lcd.print(address, HEX); lcd.print("       ");
    lcd.setCursor(0, 1); lcd.print(deviceName(address)); lcd.print("                ");
  }

  if (millis() - lastReport >= 1000) {
    lastReport = millis();
    Serial.print("TEMP probe="); Serial.print(hot, 2);
    Serial.print("C ambient="); Serial.print(ambient, 2);
    Serial.print("C min="); Serial.print(minimumTemp, 2);
    Serial.print("C max="); Serial.print(maximumTemp, 2);
    Serial.print(" | A0-A3=");
    Serial.print(analogRead(A0)); Serial.print(','); Serial.print(analogRead(A1));
    Serial.print(','); Serial.print(analogRead(A2)); Serial.print(','); Serial.print(analogRead(A3));
    Serial.print(" | D2-D8=");
    for (uint8_t pin = D2; pin <= D8; ++pin) Serial.print(digitalRead(pin));
    Serial.println();
  }
  delay(500);
}
