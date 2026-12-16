#include "esp_camera.h"
#include <WiFi.h>
#include "esp_http_server.h"

// ===== WIFI CONFIG =====
const char* ssid     = "Helium";
const char* password = "cyrax@abirr";
// =======================

#define PWDN_GPIO_NUM     32
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      0
#define SIOD_GPIO_NUM     26
#define SIOC_GPIO_NUM     27
#define Y9_GPIO_NUM       35
#define Y8_GPIO_NUM       34
#define Y7_GPIO_NUM       39
#define Y6_GPIO_NUM       36
#define Y5_GPIO_NUM       21
#define Y4_GPIO_NUM       19
#define Y3_GPIO_NUM       18
#define Y2_GPIO_NUM        5
#define VSYNC_GPIO_NUM    25
#define HREF_GPIO_NUM     23
#define PCLK_GPIO_NUM     22

httpd_handle_t camera_httpd = NULL;

// -----------------------------------------------
// MJPEG stream handler
// -----------------------------------------------
static esp_err_t stream_handler(httpd_req_t *req) {
  camera_fb_t *fb = NULL;
  esp_err_t res = ESP_OK;
  char part_buf[64];

  res = httpd_resp_set_type(req, "multipart/x-mixed-replace;boundary=frame");
  if (res != ESP_OK) return res;

  while (true) {
    fb = esp_camera_fb_get();
    if (!fb) {
      Serial.println("Camera capture failed — retrying...");
      esp_camera_deinit();
      delay(100);

      camera_config_t config;
      config.ledc_channel  = LEDC_CHANNEL_0;
      config.ledc_timer    = LEDC_TIMER_0;
      config.pin_d0        = Y2_GPIO_NUM;
      config.pin_d1        = Y3_GPIO_NUM;
      config.pin_d2        = Y4_GPIO_NUM;
      config.pin_d3        = Y5_GPIO_NUM;
      config.pin_d4        = Y6_GPIO_NUM;
      config.pin_d5        = Y7_GPIO_NUM;
      config.pin_d6        = Y8_GPIO_NUM;
      config.pin_d7        = Y9_GPIO_NUM;
      config.pin_xclk      = XCLK_GPIO_NUM;
      config.pin_pclk      = PCLK_GPIO_NUM;
      config.pin_vsync     = VSYNC_GPIO_NUM;
      config.pin_href      = HREF_GPIO_NUM;
      config.pin_sscb_sda  = SIOD_GPIO_NUM;
      config.pin_sscb_scl  = SIOC_GPIO_NUM;
      config.pin_pwdn      = PWDN_GPIO_NUM;
      config.pin_reset     = RESET_GPIO_NUM;
      config.xclk_freq_hz  = 20000000;
      config.pixel_format  = PIXFORMAT_JPEG;
      config.frame_size    = FRAMESIZE_VGA;
      config.jpeg_quality  = 10;
      config.fb_count      = 1;
      esp_camera_init(&config);
      delay(100);
      continue;
    }

    size_t hlen = snprintf(part_buf, sizeof(part_buf),
      "--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n",
      fb->len);

    res = httpd_resp_send_chunk(req, part_buf, hlen);
    if (res == ESP_OK)
      res = httpd_resp_send_chunk(req, (const char *)fb->buf, fb->len);
    if (res == ESP_OK)
      res = httpd_resp_send_chunk(req, "\r\n", 2);

    esp_camera_fb_return(fb);
    if (res != ESP_OK) break;
  }
  return res;
}

// -----------------------------------------------
// Snapshot handler
// -----------------------------------------------
static esp_err_t snapshot_handler(httpd_req_t *req) {
  camera_fb_t *fb = esp_camera_fb_get();
  if (!fb) {
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }
  httpd_resp_set_type(req, "image/jpeg");
  httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=snapshot.jpg");
  esp_err_t res = httpd_resp_send(req, (const char *)fb->buf, fb->len);
  esp_camera_fb_return(fb);
  return res;
}

// -----------------------------------------------
// Root page — fullscreen wide view
// -----------------------------------------------
static esp_err_t index_handler(httpd_req_t *req) {
  const char* html = R"rawhtml(
<!DOCTYPE html>
<html>
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0, user-scalable=no">
  <title>CAM</title>
  <style>
    * { margin: 0; padding: 0; box-sizing: border-box; }
    body {
      background: #000;
      width: 100vw;
      height: 100vh;
      overflow: hidden;
      display: flex;
      flex-direction: column;
    }
    #stream {
      width: 100vw;
      height: 56.25vw;
      object-fit: cover;
      display: block;
      flex-shrink: 0;
    }
    @media (orientation: landscape) {
      #stream { width: 100vw; height: 100vh; object-fit: fill; }
      .bar { display: none; }
    }
    .bar {
      background: #111;
      padding: 10px 16px;
      display: flex;
      align-items: center;
      justify-content: space-between;
      gap: 10px;
      flex-shrink: 0;
    }
    .status-dot {
      width: 8px; height: 8px;
      border-radius: 50%;
      background: #4caf50;
      display: inline-block;
      margin-right: 6px;
      animation: pulse 2s infinite;
    }
    .status-dot.error { background: #f44336; animation: none; }
    @keyframes pulse { 0%,100%{opacity:1} 50%{opacity:0.4} }
    .status-text { font-size: 13px; color: #aaa; font-family: sans-serif; }
    .btn-row { display: flex; gap: 8px; }
    button {
      background: #222; color: #eee;
      border: 1px solid #444;
      padding: 7px 16px;
      border-radius: 6px;
      cursor: pointer;
      font-size: 13px;
      font-family: sans-serif;
      transition: background 0.15s;
      white-space: nowrap;
    }
    button:hover { background: #333; }
    button.paused { background: #1a3a22; border-color: #4caf50; color: #4caf50; }
    #fsBtn { background: #1a1a2e; border-color: #4444aa; color: #aaaaee; }
    #fsBtn:hover { background: #22224a; }
  </style>
</head>
<body>

  <img id="stream" src="/stream" onload="onLoad()" onerror="onErr()">

  <div class="bar">
    <div>
      <span class="status-dot" id="dot"></span>
      <span class="status-text" id="statusText">Connecting...</span>
    </div>
    <div class="btn-row">
      <button id="pauseBtn" onclick="toggleStream()">&#9646;&#9646; Pause</button>
      <button onclick="snapshot()">&#128247; Save</button>
      <button id="fsBtn" onclick="goFullscreen()">&#x26F6; Fullscreen</button>
    </div>
  </div>

  <script>
    let streaming = true;

    function onLoad() {
      document.getElementById('statusText').textContent = 'Live';
      document.getElementById('dot').className = 'status-dot';
    }
    function onErr() {
      document.getElementById('statusText').textContent = 'Error — retrying...';
      document.getElementById('dot').className = 'status-dot error';
      setTimeout(() => {
        if (streaming)
          document.getElementById('stream').src = '/stream?' + Date.now();
      }, 3000);
    }
    function toggleStream() {
      const img = document.getElementById('stream');
      const btn = document.getElementById('pauseBtn');
      if (streaming) {
        img.src = '';
        btn.textContent = '▶ Resume';
        btn.classList.add('paused');
        document.getElementById('statusText').textContent = 'Paused';
        document.getElementById('dot').className = 'status-dot error';
      } else {
        img.src = '/stream?' + Date.now();
        btn.textContent = '⏸ Pause';
        btn.classList.remove('paused');
        document.getElementById('statusText').textContent = 'Connecting...';
        document.getElementById('dot').className = 'status-dot';
      }
      streaming = !streaming;
    }
    function snapshot() {
      const a = document.createElement('a');
      a.href = '/snapshot';
      a.download = 'cam_' + Date.now() + '.jpg';
      a.click();
    }
    function goFullscreen() {
      const el = document.documentElement;
      if (el.requestFullscreen)            el.requestFullscreen();
      else if (el.webkitRequestFullscreen) el.webkitRequestFullscreen();
      else if (el.mozRequestFullScreen)    el.mozRequestFullScreen();
    }
    let watchdog;
    function resetWatchdog() {
      clearTimeout(watchdog);
      watchdog = setTimeout(() => {
        if (streaming)
          document.getElementById('stream').src = '/stream?' + Date.now();
      }, 10000);
    }
    document.getElementById('stream').addEventListener('load', resetWatchdog);
    resetWatchdog();
  </script>
</body>
</html>
)rawhtml";

  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, html, strlen(html));
}

// -----------------------------------------------
// Start web server
// -----------------------------------------------
void startCameraServer() {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.server_port = 80;

  httpd_uri_t index_uri    = { .uri = "/",         .method = HTTP_GET, .handler = index_handler    };
  httpd_uri_t stream_uri   = { .uri = "/stream",   .method = HTTP_GET, .handler = stream_handler   };
  httpd_uri_t snapshot_uri = { .uri = "/snapshot", .method = HTTP_GET, .handler = snapshot_handler };

  if (httpd_start(&camera_httpd, &config) == ESP_OK) {
    httpd_register_uri_handler(camera_httpd, &index_uri);
    httpd_register_uri_handler(camera_httpd, &stream_uri);
    httpd_register_uri_handler(camera_httpd, &snapshot_uri);
    Serial.println("Web server started");
  } else {
    Serial.println("Failed to start web server!");
  }
}

// -----------------------------------------------
// SETUP
// -----------------------------------------------
void setup() {
  Serial.begin(115200);
  Serial.println("\nESP32-CAM starting...");

  camera_config_t config;
  config.ledc_channel  = LEDC_CHANNEL_0;
  config.ledc_timer    = LEDC_TIMER_0;
  config.pin_d0        = Y2_GPIO_NUM;
  config.pin_d1        = Y3_GPIO_NUM;
  config.pin_d2        = Y4_GPIO_NUM;
  config.pin_d3        = Y5_GPIO_NUM;
  config.pin_d4        = Y6_GPIO_NUM;
  config.pin_d5        = Y7_GPIO_NUM;
  config.pin_d6        = Y8_GPIO_NUM;
  config.pin_d7        = Y9_GPIO_NUM;
  config.pin_xclk      = XCLK_GPIO_NUM;
  config.pin_pclk      = PCLK_GPIO_NUM;
  config.pin_vsync     = VSYNC_GPIO_NUM;
  config.pin_href      = HREF_GPIO_NUM;
  config.pin_sscb_sda  = SIOD_GPIO_NUM;
  config.pin_sscb_scl  = SIOC_GPIO_NUM;
  config.pin_pwdn      = PWDN_GPIO_NUM;
  config.pin_reset     = RESET_GPIO_NUM;
  config.xclk_freq_hz  = 20000000;
  config.pixel_format  = PIXFORMAT_JPEG;

  if (psramFound()) {
    config.frame_size   = FRAMESIZE_VGA;
    config.jpeg_quality = 10;
    config.fb_count     = 1;
    Serial.println("PSRAM found — VGA 640x480");
  } else {
    config.frame_size   = FRAMESIZE_QVGA;
    config.jpeg_quality = 12;
    config.fb_count     = 1;
    Serial.println("No PSRAM — QVGA 320x240");
  }

  // Power-cycle the camera before init
  pinMode(PWDN_GPIO_NUM, OUTPUT);
  digitalWrite(PWDN_GPIO_NUM, HIGH);
  delay(100);
  digitalWrite(PWDN_GPIO_NUM, LOW);
  delay(100);

  esp_err_t cam_err = esp_camera_init(&config);
  if (cam_err != ESP_OK) {
    Serial.printf("Camera init FAILED: 0x%x — restarting in 3s\n", cam_err);
    delay(3000);
    ESP.restart();
    return;
  }
  Serial.println("Camera init OK");

  sensor_t *s = esp_camera_sensor_get();
  s->set_vflip(s, 1);
  s->set_hmirror(s, 1);
  s->set_whitebal(s, 1);
  s->set_awb_gain(s, 1);
  s->set_exposure_ctrl(s, 1);
  s->set_aec2(s, 1);
  s->set_gain_ctrl(s, 1);

  // ---- Connect to WiFi router ----
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);

  Serial.print("Connecting to WiFi");
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
    attempts++;
    if (attempts > 40) {
      // 20 seconds timeout — restart and try again
      Serial.println("\nWiFi failed — restarting...");
      delay(1000);
      ESP.restart();
    }
  }

  Serial.println("\nWiFi connected!");
  Serial.println("\n=============================");
  Serial.print  ("  SSID : "); Serial.println(ssid);
  Serial.print  ("  IP   : "); Serial.println(WiFi.localIP());
  Serial.print  ("  Open : http://"); Serial.println(WiFi.localIP());
  Serial.println("=============================\n");

  startCameraServer();
  Serial.println("Ready!");
}

// -----------------------------------------------
// LOOP
// -----------------------------------------------
void loop() {
  // Auto-reconnect if WiFi drops
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi lost — reconnecting...");
    WiFi.reconnect();
    int attempts = 0;
    while (WiFi.status() != WL_CONNECTED) {
      delay(500);
      Serial.print(".");
      attempts++;
      if (attempts > 40) {
        Serial.println("\nReconnect failed — restarting...");
        ESP.restart();
      }
    }
    Serial.println("\nReconnected! IP: " + WiFi.localIP().toString());
  }
  delay(5000);
}