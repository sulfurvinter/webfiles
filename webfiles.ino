// 2026-02-13 - Claude: Replaced backlight pinMode/digitalWrite with ledcAttach/ledcWrite
#include <Adafruit_GFX.h>    // Core graphics library
#include <Adafruit_ST7789.h> // Hardware-specific library for ST7789
#include <SPI.h>
#include <SD.h>
#include <WiFi.h>
#include <WebServer.h>

// ===== MODULE SELECTION =====
// Uncomment ONE of the following:
// #define MODULE_NO_TOUCH   // ESP32-C6 CAN sender board (1.47" LCD, no touch)
#define MODULE_TOUCH_LCD       // ESP32-C6 touch LCD board (with touch, SD, IMU)

// ===== PIN DEFINITIONS =====

#ifdef MODULE_NO_TOUCH
  // --- LCD ---
  #define TFT_CS        14
  #define TFT_RST       21
  #define TFT_DC        15
  #define TFT_MOSI      6
  #define TFT_SCLK      7
  // --- Backlight ---
  #define LCD_BL        22
  // --- Button ---
  #define BOOT_BUTTON_PIN 9
#endif

#ifdef MODULE_TOUCH_LCD
  // --- LCD ---
  #define TFT_CS        14
  #define TFT_RST       22
  #define TFT_DC        15
  #define TFT_MOSI      2   // lcd_din
  #define TFT_SCLK      1   // lcd_clk
  // --- Backlight ---
  #define LCD_BL        23
  // --- Button ---
  #define BOOT_BUTTON_PIN 9
  // --- Touch (I2C) ---
  #define TP_SDA        18
  #define TP_SCL        19
  #define TP_RST        20
  #define TP_INT        21
  // --- SD Card ---
  #define SD_MISO       3
  #define SD_MOSI       2
  #define SD_CLK        1
  #define SD_CS         4
  // --- IMU QMI8658 (I2C, shared bus with touch) ---
  #define IMU_SDA       18
  #define IMU_SCL       19
  #define IMU_INT1      5
  #define IMU_INT2      6
#endif

// Backlight PWM
#define Frequency     1000
#define Resolution    10

// WiFi AP settings
const char* ap_ssid = "webfiles";
const char* ap_pass = "12345678";

Adafruit_ST7789 tft = Adafruit_ST7789(TFT_CS, TFT_DC, TFT_RST);
WebServer server(80);

bool sdReady = false;
String uploadDir = "/";  // current upload target directory

// Button debounce
int buttonState          = HIGH;
int lastButtonReading    = HIGH;
unsigned long lastDebounceTime = 0;
const unsigned long debounceDelay = 30;

void drawScreen() {
  tft.fillScreen(ST77XX_BLACK);

  // AP name
  tft.setTextSize(1);
  tft.setTextColor(ST77XX_GREEN, ST77XX_BLACK);
  tft.setCursor(10, 5);
  tft.print("AP: ");
  tft.print(ap_ssid);

  // IP address
  tft.setCursor(10, 18);
  tft.print("IP: ");
  tft.print(WiFi.softAPIP().toString());

  // SD status
  tft.setCursor(10, 31);
  if (sdReady) {
    tft.setTextColor(ST77XX_GREEN, ST77XX_BLACK);
    tft.print("SD: OK");
  } else {
    tft.setTextColor(ST77XX_RED, ST77XX_BLACK);
    tft.print("SD: NOT FOUND");
  }

  // Title
  tft.setTextSize(2);
  tft.setTextColor(ST77XX_WHITE, ST77XX_BLACK);
  tft.setCursor(10, 50);
  tft.print("Webfiles");

  // List files on LCD
  if (sdReady) {
    tft.setTextSize(1);
    tft.setTextColor(ST77XX_CYAN, ST77XX_BLACK);
    File root = SD.open("/");
    int y = 75;
    int count = 0;
    while (true) {
      File entry = root.openNextFile();
      if (!entry) break;
      if (y > 290) {
        tft.setCursor(10, y);
        tft.print("...");
        entry.close();
        break;
      }
      tft.setCursor(10, y);
      if (entry.isDirectory()) {
        tft.print("[");
        tft.print(entry.name());
        tft.print("]");
      } else {
        tft.print(entry.name());
        tft.setCursor(120, y);
        tft.print(entry.size());
        tft.print("B");
      }
      y += 12;
      count++;
      entry.close();
    }
    root.close();
    if (count == 0) {
      tft.setCursor(10, 75);
      tft.print("(empty)");
    }
  }

  // Hint
  tft.setTextSize(1);
  tft.setTextColor(ST77XX_YELLOW, ST77XX_BLACK);
  tft.setCursor(10, 305);
  tft.print("Button: refresh file list");
}

String formatSize(size_t bytes) {
  if (bytes >= 1048576) return String(bytes / 1048576) + " MB";
  if (bytes >= 1024) return String(bytes / 1024) + " KB";
  return String(bytes) + " B";
}

void handleBrowse() {
  String path = "/";
  if (server.hasArg("dir")) {
    path = server.arg("dir");
  }
  // Ensure path ends with /
  if (!path.endsWith("/")) path += "/";

  String html = "<!DOCTYPE html><html><head>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1'>";
  html += "<title>Webfiles</title>";
  html += "<style>";
  html += "body{font-family:sans-serif;background:#1a1a2e;color:#fff;margin:20px;}";
  html += "h1{color:#e0e0e0;}";
  html += ".path{color:#00bcd4;font-size:18px;margin:10px 0;word-break:break-all;}";
  html += "table{width:100%;border-collapse:collapse;margin-top:10px;}";
  html += "th{text-align:left;background:#16213e;padding:10px;color:#00bcd4;}";
  html += "td{padding:8px 10px;border-bottom:1px solid #333;}";
  html += "a{color:#00bcd4;text-decoration:none;}";
  html += "a:hover{text-decoration:underline;}";
  html += ".status{color:#4caf50;}";
  html += ".err{color:#f44336;}";
  html += ".upload-box{background:#16213e;padding:15px;margin:15px 0;border-radius:5px;}";
  html += "button{padding:8px 20px;background:#00bcd4;color:#fff;border:none;cursor:pointer;font-size:14px;border-radius:3px;}";
  html += "</style></head><body>";
  html += "<h1>Webfiles - SD Card</h1>";

  if (!sdReady) {
    html += "<p class='err'>SD card not found</p>";
    html += "</body></html>";
    server.send(200, "text/html", html);
    return;
  }

  html += "<p class='status'>SD card mounted</p>";
  html += "<div class='path'>&#128194; " + path + "</div>";

  // Upload form
  html += "<div class='upload-box'>";
  html += "<b>Upload to: " + path + "</b><br><br>";
  html += "<input type='file' id='fileInput' style='color:#fff;margin-right:10px;'>";
  html += "<button onclick='doUpload()'>Upload</button>";
  html += "<div id='prog' style='display:none;margin-top:10px;'>";
  html += "<div style='background:#333;height:20px;width:100%;'>";
  html += "<div id='bar' style='background:#00bcd4;height:100%;width:0%;transition:width 0.2s;'></div></div>";
  html += "<span id='pct' style='font-size:12px;'>0%</span></div></div>";

  // JavaScript for upload with dir parameter
  html += "<script>";
  html += "var curDir='" + path + "';";
  html += "function doUpload(){";
  html += "var f=document.getElementById('fileInput').files[0];";
  html += "if(!f)return;";
  html += "var fd=new FormData();fd.append('file',f);fd.append('dir',curDir);";
  html += "var xhr=new XMLHttpRequest();";
  html += "document.getElementById('prog').style.display='block';";
  html += "xhr.upload.onprogress=function(e){";
  html += "if(e.lengthComputable){var p=Math.round(e.loaded/e.total*100);";
  html += "document.getElementById('bar').style.width=p+'%';";
  html += "document.getElementById('pct').textContent=p+'%';}};";
  html += "xhr.onload=function(){location.reload();};";
  html += "xhr.open('POST','/upload');xhr.send(fd);}";
  html += "</script>";

  // Navigation: parent dir link
  html += "<table><tr><th>Name</th><th>Size</th></tr>";
  if (path != "/") {
    // Build parent path
    String parent = path.substring(0, path.length() - 1);
    int lastSlash = parent.lastIndexOf('/');
    if (lastSlash <= 0) parent = "/"; else parent = parent.substring(0, lastSlash + 1);
    html += "<tr><td><a href='/browse?dir=" + parent + "'>&#128281; ..</a></td><td></td></tr>";
  }

  // List current directory
  File dir = SD.open(path);
  if (dir) {
    while (true) {
      File entry = dir.openNextFile();
      if (!entry) break;
      String name = entry.name();
      if (entry.isDirectory()) {
        String fullPath = path + name + "/";
        html += "<tr><td><a href='/browse?dir=" + fullPath + "'>&#128193; " + name + "/</a></td><td>DIR</td></tr>";
      } else {
        html += "<tr><td>&#128196; " + name + "</td><td>" + formatSize(entry.size()) + "</td></tr>";
      }
      entry.close();
    }
    dir.close();
  }
  html += "</table>";

  html += "</body></html>";
  server.send(200, "text/html", html);
}

File uploadFile;

void handleUpload() {
  HTTPUpload& upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    // Get target directory from form data
    if (server.hasArg("dir")) {
      uploadDir = server.arg("dir");
    } else {
      uploadDir = "/";
    }
    if (!uploadDir.endsWith("/")) uploadDir += "/";
    String filename = uploadDir + upload.filename;
    Serial.print("Upload start: ");
    Serial.println(filename);
    uploadFile = SD.open(filename, FILE_WRITE);
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (uploadFile) {
      uploadFile.write(upload.buf, upload.currentSize);
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    if (uploadFile) {
      uploadFile.close();
      Serial.print("Upload done: ");
      Serial.print(upload.filename);
      Serial.print(" -> ");
      Serial.print(uploadDir);
      Serial.print(" (");
      Serial.print(upload.totalSize);
      Serial.println(" bytes)");
      drawScreen();
    }
  }
}

void handleUploadComplete() {
  String dir = "/";
  if (server.hasArg("dir")) dir = server.arg("dir");
  server.sendHeader("Location", "/browse?dir=" + dir);
  server.send(303);
}

void setup() {
  Serial.begin(9600);
  sleep(3);
  Serial.println("Webfiles");

  // Backlight on
  ledcAttach(LCD_BL, Frequency, Resolution);
  ledcWrite(LCD_BL, 70);
  Serial.println("Backlight set via ledcAttach/ledcWrite");

  // Display init
  SPI.begin(TFT_SCLK, SD_MISO, TFT_MOSI, TFT_CS);
  tft.init(172, 320, SPI_MODE3);
  tft.setRotation(0);
  // Fix mirrored display: override MADCTL to flip X axis
  uint8_t madctl = ST77XX_MADCTL_MY | ST77XX_MADCTL_RGB;
  tft.sendCommand(ST77XX_MADCTL, &madctl, 1);
  tft.setSPISpeed(40000000);
  tft.fillScreen(ST77XX_BLACK);

  // Button init
  pinMode(BOOT_BUTTON_PIN, INPUT_PULLUP);

  // SD card init (shares SPI bus with LCD, separate CS)
  if (SD.begin(SD_CS, SPI)) {
    sdReady = true;
    Serial.println("SD card mounted");
    Serial.print("SD size: ");
    Serial.print(SD.cardSize() / (1024 * 1024));
    Serial.println(" MB");
  } else {
    sdReady = false;
    Serial.println("SD card mount failed");
  }

  // WiFi AP
  WiFi.softAP(ap_ssid, ap_pass);
  Serial.print("AP started: ");
  Serial.println(ap_ssid);
  Serial.print("IP: ");
  Serial.println(WiFi.softAPIP());

  // Web server
  server.on("/", HTTP_GET, []() {
    server.sendHeader("Location", "/browse?dir=/");
    server.send(303);
  });
  server.on("/browse", HTTP_GET, handleBrowse);
  server.on("/upload", HTTP_POST, handleUploadComplete, handleUpload);
  server.begin();
  Serial.println("Web server started");

  drawScreen();
}

void loop() {
  server.handleClient();

  int reading = digitalRead(BOOT_BUTTON_PIN);

  if (reading != lastButtonReading) {
    lastDebounceTime = millis();
  }

  if ((millis() - lastDebounceTime) > debounceDelay) {
    if (reading != buttonState) {
      buttonState = reading;
      // Button press (active LOW with INPUT_PULLUP)
      if (buttonState == LOW) {
        Serial.println("Button: refreshing file list");
        drawScreen();
      }
    }
  }

  lastButtonReading = reading;
}
