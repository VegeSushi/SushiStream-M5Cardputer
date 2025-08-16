#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <JPEGDecoder.h>
#include <M5Cardputer.h>
#include <SD.h>

String ssid;
String password;
String base;

bool loadConfig() {
  if (!SD.begin(12)) {
    return false;
  }

  File file = SD.open("/stream.json");
  if (!file) {
    return false;
  }

  size_t size = file.size();
  if (size > 2048) {
    file.close();
    return false;
  }

  std::unique_ptr<char[]> buf(new char[size + 1]);
  file.readBytes(buf.get(), size);
  buf[size] = '\0';
  file.close();

  StaticJsonDocument<512> doc;
  DeserializationError error = deserializeJson(doc, buf.get());
  if (error) {
    return false;
  }

  ssid = doc["ssid"].as<String>();
  password = doc["password"].as<String>();
  base = doc["base"].as<String>();

  return true;
}

struct Video {
  String title;
  String url;
  String uploader;
};

const int MAX_VIDEOS = 100;
Video videos[MAX_VIDEOS];
int videoCount = 0;
int selectedIndex = 0;
bool playing = false;

void fetchVideos() {
  HTTPClient http;
  String apiUrl = String(base) + "/api/videos";
  http.begin(apiUrl);
  int httpCode = http.GET();

  if (httpCode == HTTP_CODE_OK) {
    String payload = http.getString();

    StaticJsonDocument<4096> doc;  
    DeserializationError error = deserializeJson(doc, payload);

    if (!error) {
      videoCount = 0;
      for (JsonObject obj : doc.as<JsonArray>()) {
        if (videoCount >= MAX_VIDEOS) break;

        videos[videoCount].title    = obj["title"].as<String>();
        videos[videoCount].url      = obj["url"].as<String>();
        videos[videoCount].uploader = obj["uploader"].as<String>();
        videoCount++;
      }
    } else {
      M5Cardputer.Display.print("JSON parsing error...");
      Serial.println(error.c_str());
    }
  } else {
    M5Cardputer.Display.print("Failed to fetch videos...");
  }

  http.end();
}

void drawJPEG(int x, int y) {
  int mcu_w = JpegDec.MCUWidth;
  int mcu_h = JpegDec.MCUHeight;
  int mcu_x = 0;
  int mcu_y = 0;

  while (JpegDec.read()) {
    uint16_t* pImage = JpegDec.pImage;
    int mcu_pixels = mcu_w * mcu_h;
    for (int i = 0; i < mcu_pixels; i++) {
      pImage[i] = (pImage[i] << 8) | (pImage[i] >> 8);
    }

    int block_w = (mcu_x + mcu_w <= JpegDec.width) ? mcu_w : (JpegDec.width - mcu_x);
    int block_h = (mcu_y + mcu_h <= JpegDec.height) ? mcu_h : (JpegDec.height - mcu_y);

    M5Cardputer.Display.pushImage(
      x + mcu_x,
      y + mcu_y,
      block_w,
      block_h,
      pImage
    );

    mcu_x += mcu_w;
    if (mcu_x >= JpegDec.width) {
      mcu_x = 0;
      mcu_y += mcu_h;
    }
  }
}

void playMJPEG(const char* url) {
  HTTPClient http;
  http.begin(url);
  http.setTimeout(5000); 
  
  int httpCode = http.GET();

  if (httpCode == HTTP_CODE_OK) {
    WiFiClient* stream = http.getStreamPtr();

    while (stream->connected() || stream->available()) {
      if (stream->read() == 0xFF && stream->peek() == 0xD8) {
        
        static uint8_t jpg_buf[65 * 1024];
        size_t jpg_buf_size = 0;
        bool frame_complete = false;

        jpg_buf[jpg_buf_size++] = 0xFF;
        jpg_buf[jpg_buf_size++] = stream->read();

        int c = 0;
        int retry_count = 0;
        const int max_retries = 150;
        const int retry_delay_ms = 5;

        while (true) {
          c = stream->read();

          if (c >= 0) {
            retry_count = 0;
          } else {
            if (stream->connected() && retry_count < max_retries) {
              retry_count++;
              delay(retry_delay_ms);
              continue;
            } else {
              break;
            }
          }
          
          jpg_buf[jpg_buf_size++] = c;
          
          if (jpg_buf_size >= sizeof(jpg_buf)) {
            break; 
          }

          if (jpg_buf_size > 2 &&
              jpg_buf[jpg_buf_size - 2] == 0xFF &&
              jpg_buf[jpg_buf_size - 1] == 0xD9) {
            frame_complete = true;
            break;
          }
        }

        if (frame_complete && JpegDec.decodeArray(jpg_buf, jpg_buf_size) == 1) {
          drawJPEG(0, 0);
        }
      }
    }
  }
  
  http.end();
  delay(100);
}

void showVideoInfo() {
  M5Cardputer.Display.fillScreen(TFT_BLACK);
  M5Cardputer.Display.setCursor(10, 10);
  if (videoCount == 0) {
    M5Cardputer.Display.println("No videos found.");
    return;
  }
  M5Cardputer.Display.printf("Video %d/%d\n", selectedIndex+1, videoCount);
  M5Cardputer.Display.printf("Title: %s\n", videos[selectedIndex].title.c_str());
  M5Cardputer.Display.printf("Uploader: %s\n", videos[selectedIndex].uploader.c_str());
  //M5Cardputer.Display.printf("URL: %s\n", videos[selectedIndex].url.c_str());
  M5Cardputer.Display.println("\n<- / -> to select");
  M5Cardputer.Display.println("Space to play");
}

void setup() {
  M5Cardputer.begin();
  M5Cardputer.Display.setRotation(1);
  M5Cardputer.Display.fillScreen(TFT_BLACK);
  M5Cardputer.Display.setTextSize(1);
  M5Cardputer.Display.setTextColor(TFT_WHITE);
  M5Cardputer.Display.setCursor(10, 10);
  M5Cardputer.Display.println("Loading config...");

  if (!loadConfig()) {
    M5Cardputer.Display.println("Failed to load config!");
    while (true) delay(1000);
  }
  
  M5Cardputer.Display.println("Connecting to WiFi...");
  
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    M5Cardputer.Display.print(".");
  }
  M5Cardputer.Display.fillScreen(TFT_BLACK);

  fetchVideos();
  showVideoInfo();
}

void loop() {
  M5Cardputer.update();

  if (M5Cardputer.Keyboard.isChange()) {
    if (M5Cardputer.Keyboard.isPressed()) {
      Keyboard_Class::KeysState status = M5Cardputer.Keyboard.keysState();

      if (videoCount == 0) {
        showVideoInfo();
        return;
      }

      if (!playing) {
        // Handle navigation and play
        for (auto k : status.word) {
          if (k == ',') {  // Left
            selectedIndex = (selectedIndex + videoCount - 1) % videoCount;
            showVideoInfo();
            break;
          } else if (k == '/') {  // Right
            selectedIndex = (selectedIndex + 1) % videoCount;
            showVideoInfo();
            break;
          } else if (k == ' ') {  // Space
            playing = true;
            String fullUrl = String(base) + videos[selectedIndex].url;
            playMJPEG(fullUrl.c_str());
            playing = false;
            showVideoInfo();
            break;
          }
        }
      }
    } 
  }

  delay(50);
}
