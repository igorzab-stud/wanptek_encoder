#include <SPI.h>
#include <Wire.h>
#include <EEPROM.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SH110X.h>
#include <Adafruit_MCP4725.h>

#define OLED_CS    10
#define OLED_DC     9
#define OLED_RST    8
Adafruit_SH1106G display = Adafruit_SH1106G(128, 64, &SPI, OLED_DC, OLED_RST, OLED_CS);

Adafruit_MCP4725 dacV; // ADDR 0x60
Adafruit_MCP4725 dacA; // ADDR 0x61

const int encV_CLK = 2; const int encV_DT = 3; const int encV_SW = 4;
const int encA_CLK = 5; const int encA_DT = 6; const int encA_SW = 7;

// EEPROM Memory Map
const int EEPROM_PRESETS = 0; // Bytes 0-11
const int EEPROM_LAST_V = 12; // Bytes 12-15
const int EEPROM_LAST_A = 16; // Bytes 16-19

float targetV = 0.0;
float targetA = 0.0;
float presets[3] = {3.3, 5.0, 12.0};

int lastClkV, lastClkA;
bool isCoarseV = true; 
bool isCoarseA = true; 

bool inPresetMode = false;
int selectedPreset = 0;
unsigned long btnTimer = 0;
unsigned long btnTimerA = 0;

unsigned long lastMoveTime = 0;
bool needsSaving = false;

void setup() {
  display.begin(0, true);
  display.setRotation(2); // Flips screen 180 degrees
  display.setTextColor(SH110X_WHITE);
  
  dacV.begin(0x60);
  dacA.begin(0x61);

  pinMode(encV_CLK, INPUT); pinMode(encV_DT, INPUT); pinMode(encV_SW, INPUT_PULLUP);
  pinMode(encA_CLK, INPUT); pinMode(encA_DT, INPUT); pinMode(encA_SW, INPUT_PULLUP);
  
  lastClkV = digitalRead(encV_CLK);
  lastClkA = digitalRead(encA_CLK);

  for(int i=0; i<3; i++) {
    float val;
    EEPROM.get(EEPROM_PRESETS + (i * sizeof(float)), val);
    if(val >= 0 && val <= 32) presets[i] = val;
  }

  EEPROM.get(EEPROM_LAST_V, targetV);
  if(isnan(targetV) || targetV < 0 || targetV > 32) targetV = 0.0; 
  
  EEPROM.get(EEPROM_LAST_A, targetA);
  if(isnan(targetA) || targetA < 0 || targetA > 6.2) targetA = 0.0; 
  
  updatePSU();
}

void loop() {
  handleEncoders();
  handleButtons();

  // Auto-Save: 2 seconds after the user stops turning the knob
  if (needsSaving && (millis() - lastMoveTime > 2000)) {
    EEPROM.put(EEPROM_LAST_V, targetV);
    EEPROM.put(EEPROM_LAST_A, targetA);
    needsSaving = false;
  }
}

void handleEncoders() {
  // Voltage Encoder (Interrupt Pins D2/D3)
  int curV = digitalRead(encV_CLK);
  if (curV != lastClkV && curV == LOW) {
    if (inPresetMode) {
      if (digitalRead(encV_DT) != curV) selectedPreset = (selectedPreset + 1) % 3;
      else selectedPreset = (selectedPreset + 2) % 3;
    } else {
      float step = isCoarseV ? 1.0 : 0.05;
      if (digitalRead(encV_DT) != curV) targetV += step; else targetV -= step;
      targetV = constrain(targetV, 0, 32.0); 
      
      lastMoveTime = millis();
      needsSaving = true;
    }
    updatePSU();
  }
  lastClkV = curV;

  int curA = digitalRead(encA_CLK);
  if (curA != lastClkA && curA == LOW) {
    float stepA = isCoarseA ? 1.0 : 0.05;
    if (digitalRead(encA_DT) != curA) targetA += stepA; else targetA -= stepA;
    // Constrained to 6.2A based on max physical reading of 6.17A
    targetA = constrain(targetA, 0, 6.2); 
    
    lastMoveTime = millis();
    needsSaving = true;
    updatePSU();
  }
  lastClkA = curA;
}

void handleButtons() {
  // Voltage Button: Long press for presets, short press for Coarse/Fine
  if (digitalRead(encV_SW) == LOW) {
    if (btnTimer == 0) btnTimer = millis();
  } else if (btnTimer > 0) {
    if (millis() - btnTimer > 1000) {
      if (!inPresetMode) inPresetMode = true;
      else {
        presets[selectedPreset] = targetV;
        EEPROM.put(EEPROM_PRESETS + (selectedPreset * sizeof(float)), targetV);
        inPresetMode = false;
      }
    } else {
      if (inPresetMode) {
        targetV = presets[selectedPreset];
        inPresetMode = false;
        lastMoveTime = millis();
        needsSaving = true;
      } else {
        isCoarseV = !isCoarseV;
      }
    }
    btnTimer = 0;
    updatePSU();
  }

  // Amps Button: Short press for Coarse/Fine
  if (digitalRead(encA_SW) == LOW) {
    if (btnTimerA == 0) btnTimerA = millis();
  } else if (btnTimerA > 0) {
    if (millis() - btnTimerA > 50) {
      isCoarseA = !isCoarseA;
    }
    btnTimerA = 0;
    updatePSU();
  }
}

void updatePSU() {
  int dacV_int = (129.15 * targetV) + 27.0;
  dacV_int = constrain(dacV_int, 0, 4095);
  dacV.setVoltage(dacV_int, false);

  // Calibrated formula from multimeter data
  int dacA_int = (594.1 * targetA) + 424.4;
  dacA_int = constrain(dacA_int, 0, 4095);
  dacA.setVoltage(dacA_int, false);

  display.clearDisplay();
  
  int topMargin = 10; // Prevents text from touching the top edge

  if (inPresetMode) {
    display.setTextSize(1);
    display.setCursor(0, topMargin); display.println("PRESET MENU");
    for(int i=0; i<3; i++) {
      if(i == selectedPreset) display.print("> "); else display.print("  ");
      display.print("P"); display.print(i+1); display.print(": "); 
      display.print(presets[i], 1); display.println("V");
    }
  } else {
    display.setTextSize(1);
    display.setCursor(0, topMargin);
    
    display.print("V:"); display.print(isCoarseV ? "[C]" : "[F]");
    display.print("   A:"); display.println(isCoarseA ? "[C]" : "[F]");
    
    display.setTextSize(2);
    display.setCursor(0, topMargin + 15); display.print(targetV, 2); display.print(" V");
    display.setCursor(0, topMargin + 40); display.print(targetA, 2); display.print(" A");
  }
  display.display();
}