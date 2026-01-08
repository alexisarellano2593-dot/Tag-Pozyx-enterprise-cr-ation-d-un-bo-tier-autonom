#include <Wire.h>
#include <SPI.h>
#include "Adafruit_ThinkInk.h"

/* =========================
   Pines ESP8266 ↔ BATT-MON 3
   ========================= */
const int PIN_SCL = 5;   // GPIO5
const int PIN_SDA = 4;   // GPIO4
const int PIN_EN  = 10;  // GPIO10 -> EN
const int PIN_ALR = 9;   // GPIO9  -> ALR (ALERT)

/* =========================
   BQ35100 I2C
   ========================= */
const uint8_t BQ_ADDR = 0x55;

// Registros mínimos usados
const uint8_t REG_CONTROL        = 0x00;
const uint8_t REG_ACCUM_CAPACITY = 0x02;  // 4 bytes signed, µAh
const uint8_t REG_TEMPERATURE    = 0x06;  // 0.1 K
const uint8_t REG_VOLTAGE        = 0x08;  // mV
const uint8_t REG_BATT_ALERT     = 0x0B;  // flags
const uint8_t REG_CURRENT        = 0x0C;  // mA signed
const uint8_t REG_DESIGN_CAP     = 0x3C;  // mAh

// Subcomandos mínimos
const uint16_t CTRL_GAUGE_START  = 0x0011;

/* =========================
   Capacidad batería
   ========================= */
// Si pones 0 -> usa DesignCapacity del chip
const float BATTERY_CAPACITY_OVERRIDE_MAH = 1200.0f;
float g_batteryCapacity_mAh = 0.0f;

/* =========================
   Periodo de refresco
   ========================= */
const uint32_t MEASURE_PERIOD_MS = 10000;

/* =========================
   Pantalla E-Ink 2.13"
   ========================= */
#define PIN_ECS   15   // GPIO15
#define PIN_DC    0    // GPIO0
#define PIN_RST   2    // GPIO2
#define PIN_BUSY  16   // GPIO16
#define PIN_SRCS  3    // GPIO3 (RX0)
#define EPD_SPI   &SPI

ThinkInk_213_Grayscale4_T5 display(
  PIN_DC, PIN_RST, PIN_ECS, PIN_SRCS, PIN_BUSY, EPD_SPI
);

/* =========================
   Helpers I2C
   ========================= */
bool i2cWriteReg(uint8_t reg) {
  Wire.beginTransmission(BQ_ADDR);
  Wire.write(reg);
  return (Wire.endTransmission(false) == 0); // repeated start
}

bool i2cReadBytes(uint8_t startReg, uint8_t *buf, uint8_t len) {
  if (!i2cWriteReg(startReg)) return false;
  uint8_t n = Wire.requestFrom(BQ_ADDR, len);
  if (n != len) return false;
  for (uint8_t i = 0; i < len; i++) buf[i] = Wire.read();
  return true;
}

bool i2cReadWord(uint8_t reg, uint16_t &value) {
  uint8_t b[2];
  if (!i2cReadBytes(reg, b, 2)) return false;
  value = (uint16_t(b[1]) << 8) | b[0];
  return true;
}

bool i2cReadByte(uint8_t reg, uint8_t &value) {
  return i2cReadBytes(reg, &value, 1);
}

bool writeControl(uint16_t subcmd) {
  Wire.beginTransmission(BQ_ADDR);
  Wire.write(REG_CONTROL);
  Wire.write(lowByte(subcmd));
  Wire.write(highByte(subcmd));
  return (Wire.endTransmission() == 0);
}

// UsedCapacity en mAh (ACC mode)
bool readUsedCapacity_mAh(float &used_mAh) {
  uint8_t buf[4];
  if (!i2cReadBytes(REG_ACCUM_CAPACITY, buf, 4)) return false;

  int32_t raw = ( (int32_t)(uint32_t(buf[3]) << 24) |
                  (int32_t)(uint32_t(buf[2]) << 16) |
                  (int32_t)(uint32_t(buf[1]) <<  8) |
                  (int32_t)buf[0] );

  // raw en µAh, acumulando negativo al descargar
  used_mAh = raw * -0.001f; // µAh -> mAh y signo positivo en descarga
  return true;
}

bool waitAlertLow(uint32_t timeoutMs) {
  uint32_t t0 = millis();
  while (digitalRead(PIN_ALR) == HIGH) {
    if (millis() - t0 > timeoutMs) return false;
    delay(10);
  }
  return true;
}

void hex2(uint8_t v, char out[3]) {
  const char *h = "0123456789ABCDEF";
  out[0] = h[(v >> 4) & 0x0F];
  out[1] = h[v & 0x0F];
  out[2] = '\0';
}

/* =========================
   Dibujo en pantalla
   ========================= */
void dibujarMenuBateria(
  int socPct,
  float vbat,
  float current_mA,
  float temp_C,
  float used_mAh,
  float energy_mWh,
  float t_hours,
  const char* estado,
  const char* alertText
) {
  display.clearBuffer();
  display.setTextColor(EPD_BLACK);
  display.setTextSize(1);

  display.setCursor(4, 4);
  display.print("BATT-MON 3  MODE:ACC");
  display.drawLine(0, 16, display.width(), 16, EPD_BLACK);

  display.setTextSize(2);
  display.setCursor(4, 24);
  display.print("SOC ");
  display.print(socPct);
  display.print("%");

  display.setTextSize(1);

  // Barra SOC
  int bar_x = 4, bar_y = 44, bar_w = display.width() - 8, bar_h = 6;
  int fill_w = (bar_w * socPct) / 100;
  display.drawRect(bar_x, bar_y, bar_w, bar_h, EPD_BLACK);
  if (fill_w > 2) display.fillRect(bar_x + 1, bar_y + 1, fill_w - 2, bar_h - 2, EPD_BLACK);

  display.setCursor(4, 54);
  display.print("ST:");
  display.print(estado);

  char buf[20];

  display.setCursor(4, 66);
  display.print("V:");
  dtostrf(vbat, 4, 2, buf);
  display.print(buf);
  display.print("V  I:");
  dtostrf(current_mA, 5, 1, buf);
  display.print(buf);
  display.print("mA");

  display.setCursor(4, 78);
  display.print("T:");
  dtostrf(temp_C, 4, 1, buf);
  display.print(buf);
  display.print("C  Used:");
  dtostrf(used_mAh, 5, 1, buf);
  display.print(buf);
  display.print("mAh");

  display.setCursor(4, 90);
  display.print("En:");
  dtostrf(energy_mWh, 5, 1, buf);
  display.print(buf);
  display.print("mWh  L:");

  if (t_hours <= 0.0f || t_hours > 9999.0f) {
    display.print("---");
  } else if (t_hours >= 48.0f) {
    float days = t_hours / 24.0f;
    dtostrf(days, 4, 1, buf);
    display.print(buf);
    display.print("d");
  } else {
    dtostrf(t_hours, 4, 1, buf);
    display.print(buf);
    display.print("h");
  }

  display.setCursor(display.width() - 70, 4);
  display.print("ALR:");
  display.print(alertText);

  display.drawRect(0, 0, display.width() - 1, display.height() - 1, EPD_BLACK);
  display.display();
}

/* =========================
   Setup
   ========================= */
void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println();
  Serial.println(F("BQ35100 + ESP8266 + E-INK (ACC: SOC/energia/tiempo)"));

  Wire.begin(PIN_SDA, PIN_SCL);
  Wire.setClock(100000);

  pinMode(PIN_EN, OUTPUT);
  pinMode(PIN_ALR, INPUT);

  digitalWrite(PIN_EN, HIGH);
  if (!waitAlertLow(2000)) {
    Serial.println(F("WARN: ALR no bajo (timeout)."));
  }

  // Leer DesignCapacity (si luego haces override, esto igual no estorba)
  uint16_t designCapRaw = 0;
  if (i2cReadWord(REG_DESIGN_CAP, designCapRaw)) {
    g_batteryCapacity_mAh = (float)designCapRaw;
  }

  // Override opcional
  if (BATTERY_CAPACITY_OVERRIDE_MAH > 0.0f) {
    g_batteryCapacity_mAh = BATTERY_CAPACITY_OVERRIDE_MAH;
  }

  // Arrancar acumulador (ACC)
  writeControl(CTRL_GAUGE_START);

  // Pantalla
  SPI.begin();
  display.begin(THINKINK_MONO);
  display.setRotation(0);

  dibujarMenuBateria(100, 0.0f, 0.0f, 25.0f, 0.0f, 0.0f, 0.0f, "INIT", "---");
}

/* =========================
   Loop (cada 10 s)
   ========================= */
void loop() {
  uint16_t v_mv = 0, i_raw = 0, t_raw = 0;
  uint8_t battAlert = 0;

  float vbat = 0.0f, current_mA = 0.0f, t_c = 0.0f;

  if (i2cReadWord(REG_VOLTAGE, v_mv)) vbat = v_mv / 1000.0f;

  // Corriente positiva cuando descarga
  if (i2cReadWord(REG_CURRENT, i_raw)) {
    int16_t i_signed = (int16_t)i_raw;
    current_mA = -(float)i_signed;
  }

  if (i2cReadWord(REG_TEMPERATURE, t_raw)) {
    t_c = (float)t_raw / 10.0f - 273.15f;
  }

  float used_mAh = 0.0f;
  bool usedOK = readUsedCapacity_mAh(used_mAh);

  i2cReadByte(REG_BATT_ALERT, battAlert);

  // SOC (ACC): (Cnom - Used)/Cnom
  int socPct = 0;
  if (usedOK && g_batteryCapacity_mAh > 0.0f) {
    float used = used_mAh;
    if (used < 0) used = 0;
    if (used > g_batteryCapacity_mAh) used = g_batteryCapacity_mAh;

    float soc_f = ((g_batteryCapacity_mAh - used) / g_batteryCapacity_mAh) * 100.0f;
    if (soc_f < 0.0f) soc_f = 0.0f;
    if (soc_f > 100.0f) soc_f = 100.0f;
    socPct = (int)(soc_f + 0.5f);
  }

  // Estado simple
  const char* estado = "OK";
  if (socPct > 95) estado = "FULL";
  else if (socPct < 10) estado = "LOW";
  else if (socPct < 30) estado = "MED";

  // Energía consumida aprox (mWh)
  float energy_mWh = 0.0f;
  if (used_mAh > 0.0f && vbat > 0.1f) energy_mWh = used_mAh * vbat;

  // Tiempo restante (h)
  float t_hours = 0.0f;
  if (current_mA > 0.1f && g_batteryCapacity_mAh > 0.0f) {
    float usedClamp = used_mAh;
    if (usedClamp < 0) usedClamp = 0;
    if (usedClamp > g_batteryCapacity_mAh) usedClamp = g_batteryCapacity_mAh;
    float remaining_mAh = g_batteryCapacity_mAh - usedClamp;
    if (remaining_mAh < 0) remaining_mAh = 0;
    if (remaining_mAh > 0) t_hours = remaining_mAh / current_mA;
  }

  // Texto de alerta
  char alertHex[3];
  const char* alertText = "---";
  if (battAlert != 0) {
    hex2(battAlert, alertHex);
    alertText = alertHex;
  }

  // (Opcional) log mínimo
  Serial.print(F("V=")); Serial.print(vbat, 3);
  Serial.print(F(" I=")); Serial.print(current_mA, 1);
  Serial.print(F(" T=")); Serial.print(t_c, 1);
  Serial.print(F(" Used=")); Serial.print(used_mAh, 2);
  Serial.print(F(" SOC=")); Serial.print(socPct);
  Serial.print(F("% ALR=")); Serial.println(alertText);

  dibujarMenuBateria(socPct, vbat, current_mA, t_c, used_mAh, energy_mWh, t_hours, estado, alertText);

  delay(MEASURE_PERIOD_MS);
}
