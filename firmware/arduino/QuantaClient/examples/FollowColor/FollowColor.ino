// QUANTA example: an ESP32-CAM (AI-Thinker) robot that follows a red ball.
// Each frame goes to the laptop when that is faster; otherwise the board runs the built-in colour
// follower itself. Obstacle or no valid command for 200 ms: motors stop.
//
// On the laptop, in the QUANTA folder:  npx quanta-robotics start
//   (prints "robots connect to ws://<ip>:7879/"; see robot/README.md)
// Here: set WIFI_SSID, WIFI_PASS, LAPTOP_IP and the pins, then upload.
//
// Wiring (change to match your robot):
//   left motor  : H-bridge inputs on GPIO 12 / 13      right motor: GPIO 14 / 15
//   obstacle    : IR obstacle module on GPIO 2 (LOW = obstacle)
#include <QuantaClient.h>
#include <esp_camera.h>

const char* WIFI_SSID = "your-wifi";
const char* WIFI_PASS = "your-password";
const char* LAPTOP_IP = "192.168.1.20";

const int L_A = 12, L_B = 13, R_A = 14, R_B = 15, OBSTACLE_PIN = 2;
const float WHEEL_BASE_M = 0.12f;  // distance between the wheels
const float MAX_WHEEL_MPS = 0.6f;  // wheel speed at full PWM

QuantaClient robot;  // not "quanta": that name is the library's namespace
static uint8_t rgb[128 * 128 * 3];  // 49 KB: under the 50 KB frame budget

void wheel(int a, int b, float mps) {
  const int pwm = constrain(int(fabsf(mps) / MAX_WHEEL_MPS * 255.0f), 0, 255);
  analogWrite(a, mps > 0 ? pwm : 0);
  analogWrite(b, mps < 0 ? pwm : 0);
}

void drive(float v, float w) {  // m/s, rad/s (differential drive)
  wheel(L_A, L_B, v - w * WHEEL_BASE_M / 2);
  wheel(R_A, R_B, v + w * WHEEL_BASE_M / 2);
}

void stopMotors() {
  for (int p : {L_A, L_B, R_A, R_B}) analogWrite(p, 0);
}

bool startCamera() {
  camera_config_t c = {};
  c.pin_pwdn = 32; c.pin_reset = -1; c.pin_xclk = 0;
  c.pin_sccb_sda = 26; c.pin_sccb_scl = 27;
  c.pin_d7 = 35; c.pin_d6 = 34; c.pin_d5 = 39; c.pin_d4 = 36;
  c.pin_d3 = 21; c.pin_d2 = 19; c.pin_d1 = 18; c.pin_d0 = 5;
  c.pin_vsync = 25; c.pin_href = 23; c.pin_pclk = 22;
  c.xclk_freq_hz = 20000000;
  c.ledc_timer = LEDC_TIMER_0; c.ledc_channel = LEDC_CHANNEL_0;
  c.pixel_format = PIXFORMAT_RGB565;
  c.frame_size = FRAMESIZE_128X128;
  c.fb_count = 1;
  c.fb_location = CAMERA_FB_IN_DRAM;
  c.grab_mode = CAMERA_GRAB_LATEST;  // always the newest frame
  return esp_camera_init(&c) == ESP_OK;
}

void setup() {
  Serial.begin(115200);
  for (int p : {L_A, L_B, R_A, R_B}) pinMode(p, OUTPUT);
  stopMotors();  // motors off before anything else
  pinMode(OBSTACLE_PIN, INPUT_PULLUP);
  if (!startCamera()) Serial.println("camera init failed: the robot stays stopped");

  WiFi.begin(WIFI_SSID, WIFI_PASS);
  WiFi.setSleep(false);  // Wi-Fi power save adds tens of ms of latency

  robot.config.name = "esp32cam";
  robot.config.target = {220, 30, 30, 60};  // red ball: r, g, b, tolerance
  robot.onDrive(drive);
  robot.onStop(stopMotors);
  robot.obstacle([] { return digitalRead(OBSTACLE_PIN) == LOW; });
  robot.begin(LAPTOP_IP);
}

void loop() {
  robot.update();
  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) return;
  // RGB565 (big-endian from the sensor) -> RGB888.
  const int n = fb->width * fb->height;
  if (n * 3 <= int(sizeof rgb)) {
    for (int i = 0; i < n; ++i) {
      const uint16_t p = (fb->buf[2 * i] << 8) | fb->buf[2 * i + 1];
      rgb[3 * i] = (p >> 8) & 0xf8;
      rgb[3 * i + 1] = (p >> 3) & 0xfc;
      rgb[3 * i + 2] = (p << 3) & 0xf8;
    }
    robot.process(rgb, fb->width, fb->height);
  }
  esp_camera_fb_return(fb);
  robot.update();
}
