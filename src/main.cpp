#include <Arduino.h>
#include <BleCompositeHID.h>
#include <BleConnectionStatus.h>
#include <ESP32Encoder.h>
#include <KeyboardDevice.h>
#include <MouseDevice.h>

#include "config.h"
#include "log.h"

static const char* TAG = "MAIN";

const int FPS = 45;
const int DOWNSCALE = 4;
const uint8_t BUTTON_KEY = KEY_Z;  // KEY_LEFTCTRL;
static ESP32Encoder encoder;
static KeyboardDevice* keyboard;
static MouseDevice* mouse;
static BleCompositeHID compositeHID("BTLE Spinner", "Partlyhuman", 100);

volatile static bool mouseAxisY = false;
volatile static bool pressed = false;
volatile static bool lastPressed = false;
volatile static int64_t lastCount = 0;

void setup() {
  Serial.begin(115200);

  KeyboardConfiguration keyboardConfig;
  keyboardConfig.setAutoReport(false);
  keyboard = new KeyboardDevice(keyboardConfig);

  MouseConfiguration mouseConfig;
  mouseConfig.setAutoReport(false);
  mouse = new MouseDevice(mouseConfig);

  // TODO toggle this depending on mode.
  compositeHID.addDevice(keyboard);
  compositeHID.addDevice(mouse);

  compositeHID.begin();

  encoder.attachHalfQuad(PIN_ENCODER_GREEN, PIN_ENCODER_YELLOW);
  encoder.setCount(0);
  lastCount = 0;

  pinMode(PIN_BUTTON, INPUT_PULLUP);
  // attachInterrupt(PIN_BUTTON, []() { pressed = true; }, FALLING);
  // attachInterrupt(PIN_BUTTON, []() { pressed = false; }, RISING);

  delay(500);
}

void loop() {
  if (!compositeHID.isConnected()) return;
  int64_t count = encoder.getCount();
  int64_t bigDelta = (count - lastCount) / DOWNSCALE;
  int8_t delta = static_cast<int8_t>(bigDelta);
  if (abs(delta) > 0) {
    // LOGI(TAG, "%lld -> %lld %lld %d\n", lastCount, count, bigDelta, delta);
    lastCount = count;
    if (mouseAxisY) {
      mouse->mouseMove(0, delta);
    } else {
      mouse->mouseMove(delta, 0);
    }
    mouse->sendMouseReport();
  }

  pressed = digitalRead(PIN_BUTTON) == LOW;
  if (pressed != lastPressed) {
    lastPressed = pressed;
    if (pressed) {
      keyboard->keyPress(BUTTON_KEY);
      // keyboard->modifierKeyPress(BUTTON_KEY);
      LOGI(TAG, "press");
    } else {
      keyboard->keyRelease(BUTTON_KEY);
      // keyboard->modifierKeyRelease(BUTTON_KEY);
    }
    keyboard->sendKeyReport();
  }

  // if (count > INT64_MAX / 2 || count < INT64_MIN / 2) {
  //   Serial.println("Resetting to zero");
  //   encoder.setCount(0);
  //   lastCount = count = 0;
  // }
  // delay(1000);

  // WITHOUT A DELAY, ENCODER DELTAS BECOME SO SMALL THEY'RE ALWAYS ZERO.
  // DELAYS INTEGRATE CHANGES OVER TIME
  delay(1000 / FPS);
}