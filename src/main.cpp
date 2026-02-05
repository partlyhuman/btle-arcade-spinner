#include <Arduino.h>
#include <BleCompositeHID.h>
#include <BleConnectionStatus.h>
#include <ESP32Encoder.h>
#include <GamepadDevice.h>
#include <KeyboardDevice.h>
#include <MouseDevice.h>
#include <Preferences.h>

#include <algorithm>
#include <optional>

#include "config.h"
#include "log.h"

enum class Mode { MAME, Keyboard, AnalogStick, SIZE };
constexpr std::array<const char*, static_cast<size_t>(Mode::SIZE)> ModeNames{
    "Mame", "Keyboard", "AnalogStick"};
constexpr const char* to_string(Mode m) {
  return ModeNames[static_cast<size_t>(m)];
}
static Mode mode = Mode::MAME;

static const char* TAG = "MAIN";

const int ENC_PER_REVOLUTION = 600;
const int FPS = 45;
const int MOUSE_DOWNSCALE = 4;
const float GAMEPAD_DOWNSCALE = 2.25f * FPS;
const float KEYBOARD_SPEED_SEC_PER_REVOLUTION = 0.33f;
const int64_t KEYBOARD_SPEED_ENC_PER_SEC =
    ENC_PER_REVOLUTION / KEYBOARD_SPEED_SEC_PER_REVOLUTION;
const uint8_t KEY_BUTTON_A = KEY_LEFTCTRL;
const bool MOUSE_AXIS_Y = false;

static ESP32Encoder encoder;
static KeyboardDevice* keyboard;
static MouseDevice* mouse;
static GamepadDevice* gamepad;
static BleCompositeHID compositeHID("BTLE Spinner", "Partlyhuman", 100);
static Preferences prefs;

static bool pressed = false;
static bool lastPressed = false;
static int64_t lastCount = 0;

void beginCompositeHid(Mode m) {
  BLEHostConfiguration hostConfig;
  switch (m) {
    case Mode::MAME:
    case Mode::Keyboard:
      hostConfig.setPid(0xe389);
      compositeHID.addDevice(keyboard);
      compositeHID.addDevice(mouse);
      break;
    case Mode::AnalogStick:
      hostConfig.setPid(0xe38a);
      compositeHID.addDevice(gamepad);
      break;
  }
  compositeHID.deviceName =
      compositeHID.deviceName + " (" + to_string(m) + " mode)";
  compositeHID.begin(hostConfig);
}

void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.println("Setting up");

  if (prefs.begin("prefs")) {
    if (prefs.isKey("mode")) {
      mode = (Mode)prefs.getUShort("mode");
    }
  }

  // XXX debug only
  // mode = Mode::Keyboard;
  // prefs.putUShort("mode", (ushort)mode);

  KeyboardConfiguration keyboardConfig;
  keyboardConfig.setAutoReport(false);
  keyboard = new KeyboardDevice(keyboardConfig);

  MouseConfiguration mouseConfig;
  mouseConfig.setAutoReport(false);
  mouse = new MouseDevice(mouseConfig);

  GamepadConfiguration gamepadConfig;
  gamepadConfig.setControllerType(CONTROLLER_TYPE_GAMEPAD);
  gamepadConfig.setAutoReport(false);
  static_assert(INT16_MAX == 32767);
  gamepadConfig.setAxesMin(-INT16_MIN);
  gamepadConfig.setAxesMax(INT16_MAX);
  gamepadConfig.setWhichAxes(true, true, false, false, false, false, false,
                             false);
  gamepadConfig.setButtonCount(2);
  gamepadConfig.setHatSwitchCount(0);
  gamepadConfig.setIncludeXAxis(true);
  gamepadConfig.setIncludeYAxis(true);
  gamepad = new GamepadDevice(gamepadConfig);

  beginCompositeHid(mode);

  encoder.attachHalfQuad(PIN_ENCODER_GREEN, PIN_ENCODER_YELLOW);
  encoder.setCount(0);
  lastCount = 0;

  pinMode(PIN_BUTTON_A, INPUT_PULLUP);
  pinMode(0, INPUT_PULLUP);

  Serial.println("Setup complete");
}

void loop() {
  if (digitalRead(0) == LOW) {
    mode = static_cast<Mode>(((size_t)mode + 1) % (size_t)Mode::SIZE);
    LOGI(TAG, "Changing mode to %d and rebooting", (ushort)mode);
    prefs.putUShort("mode", (ushort)mode);
    compositeHID.end();
    delay(100);
    ESP.restart();
    return;
  }

  if (!compositeHID.isConnected()) return;

  int64_t count = encoder.getCount();
  int64_t bigDelta = count - lastCount;
  int8_t mouseDelta =
      std::clamp(static_cast<int8_t>(bigDelta) / MOUSE_DOWNSCALE, -127, 127);
  lastCount = count;
  switch (mode) {
    case Mode::MAME:
      if (abs(mouseDelta) > 0) {
        // LOGI(TAG, "%lld -> %lld %lld %d\n", lastCount, count, bigDelta,
        // delta);
        if (MOUSE_AXIS_Y) {
          mouse->mouseMove(0, mouseDelta);
        } else {
          mouse->mouseMove(mouseDelta, 0);
        }
        mouse->sendMouseReport();
      }
      break;
    case Mode::Keyboard: {
      static int currentDirection = 0;
      // static std::optional<uint8_t> currentKey;
      static int64_t keyboardVirtualCount = 0;
      static auto lastTime = millis();
      auto time = millis();

      auto virtualStep = KEYBOARD_SPEED_ENC_PER_SEC * (time - lastTime) / 1000;
      keyboardVirtualCount += currentDirection * virtualStep;

      auto virtualDelta = count - keyboardVirtualCount;
      // By only moving if it's more than a single frame's worth of movement, we
      // avoid bouncing back and forth
      int nextDirection =
          (virtualDelta > -virtualStep && virtualDelta < virtualStep)
              ? 0
              : (virtualDelta > 0 ? 1 : -1);

      // Serial.printf("\nreal=%lld virt=%lld virtDelta=%lld dir=%d->%d ",
      // count,
      //               keyboardVirtualCount, virtualDelta, currentDirection,
      //               nextDirection);

      if (currentDirection != nextDirection) {
        if (currentDirection != 0) {
          auto currentKey = currentDirection > 0 ? KEY_RIGHT : KEY_LEFT;
          // Serial.printf("KEYUP %d ", currentKey);
          keyboard->keyRelease(currentKey);
        }
        if (nextDirection != 0) {
          auto nextKey = nextDirection > 0 ? KEY_RIGHT : KEY_LEFT;
          // Serial.printf("KEYDOWN %d ", nextKey);
          keyboard->keyPress(nextKey);
        }
        keyboard->sendKeyReport();
        currentDirection = nextDirection;
      }

      lastTime = time;
      break;
    }
    case Mode::AnalogStick: {
      float floatValue =
          std::clamp((float)bigDelta / GAMEPAD_DOWNSCALE, -1.0f, 1.0f);
      int16_t value = floatValue * (INT16_MAX - 1);
      static int16_t lastValue = 0;
      if (value == 0 && lastValue == 0) break;
      lastValue = value;
      gamepad->setAxes(value);
      gamepad->sendGamepadReport();
      break;
    }
  }

  pressed = digitalRead(PIN_BUTTON_A) == LOW;
  if (pressed != lastPressed) {
    lastPressed = pressed;

    switch (mode) {
      case Mode::MAME:
        pressed ? keyboard->modifierKeyPress(KEY_MOD_LCTRL)
                : keyboard->modifierKeyRelease(KEY_MOD_LCTRL);
        keyboard->sendKeyReport();
        break;
      case Mode::Keyboard:
        pressed ? keyboard->keyPress(KEY_SPACE)
                : keyboard->keyRelease(KEY_SPACE);
        keyboard->sendKeyReport();
        break;
      case Mode::AnalogStick:
        pressed ? gamepad->press() : gamepad->release();
        gamepad->sendGamepadReport();
        break;
    }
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