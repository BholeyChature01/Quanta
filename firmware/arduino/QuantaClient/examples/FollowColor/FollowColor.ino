#include <QuantaClient.h>
#include <esp_camera.h>

const char* WIFI_SSID = "your-wifi";
const char* WIFI_PASS = "your-password";
const char* LAPTOP_IP = "192.168.1.20";

const int L_A = 12, L_B = 13, R_A = 14, R_B = 15, OBSTACLE_PIN = 2;
const float WHEEL_BASE_M = 0.12f;
const float MAX_WHEEL_MPS = 0.6f;

QuantaClient robot;
static uint8_t rgb[128 * 128 * 3];

void wheel(int a, int b, float mps) {
  const int pwm = constrain(int(fabsf(mps) / MAX_WHEEL_MPS * 255.0f), 0, 255);
  analogWrite(a, mps > 0 ? pwm : 0);
  analogWrite(b, mps < 0 ? pwm : 0);
}

void drive(float v, float w) {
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
  c.grab_mode = CAMERA_GRAB_LATEST;
  return esp_camera_init(&c) == ESP_OK;
}

void setup() {
  Serial.begin(115200);
  for (int p : {L_A, L_B, R_A, R_B}) pinMode(p, OUTPUT);
  stopMotors();
  pinMode(OBSTACLE_PIN, INPUT_PULLUP);
  if (!startCamera()) Serial.println("camera init failed: the robot stays stopped");

  WiFi.begin(WIFI_SSID, WIFI_PASS);
  WiFi.setSleep(false);

  robot.config.name = "esp32cam";
  robot.config.target = {220, 30, 30, 60};
  robot.onDrive(drive);
  robot.onStop(stopMotors);
  robot.obstacle([] { return digitalRead(OBSTACLE_PIN) == LOW; });
  robot.begin(LAPTOP_IP);
}

void loop() {
  robot.update();
  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) return;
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
