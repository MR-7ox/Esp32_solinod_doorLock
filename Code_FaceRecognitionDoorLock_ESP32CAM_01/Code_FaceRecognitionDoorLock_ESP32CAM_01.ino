#include "esp_camera.h"
#include <WiFi.h>
#include "esp_system.h"
#include "esp_task_wdt.h"
#define CAMERA_MODEL_WROVER_KIT
//#define CAMERA_MODEL_AI_THINKER
#include "camera_pins.h"


#define RED 13
#define GREEN 14 
#define LOCK 12

// Debug flags
#define DEBUG_MODE true
#define WDT_TIMEOUT 10  // Watchdog timeout in seconds
#define DEBUG_LEVEL 2  // Add debug levels
#define LOG_INFO(msg) if(DEBUG_LEVEL >= 1) Serial.println(msg)
#define LOG_DEBUG(msg) if(DEBUG_LEVEL >= 2) Serial.println(msg)

const char* ssid = "Mnox";
const char* password = "Itz_devzzz";

// Add boot sequence monitoring
#define BOOT_DELAY 250
#define BOOT_TIMEOUT 10000
#define BOOT_CHECK_INTERVAL 100

// Add these after your existing defines
#define BOOT_RETRY_COUNT 3
#define WIFI_RETRY_DELAY 1000

#define VOLTAGE_PIN 34  // ADC pin for voltage monitoring
#define MIN_VOLTAGE 2700 // Minimum voltage in mV

struct BootStatus {
    bool psramInit;
    bool cameraInit;
    bool wifiInit;
    unsigned long bootStart;
} bootStatus;

void startCameraServer();

boolean matchFace = false;
boolean openLock = false;
long prevMillis = 0;
int interval = 6000;

void setup() {
    // Initialize boot tracking
    bootStatus = {false, false, false, millis()};

    // Enable watchdog
    esp_task_wdt_init(WDT_TIMEOUT, true);
    esp_task_wdt_add(NULL);

    // Initialize Serial with verification and wait for stability
    Serial.begin(115200);
    delay(BOOT_DELAY);  // Allow boot messages to complete

    int attempts = 0;
    while (!Serial && attempts < 30) {
        blinkError(1);  // Single blink while waiting
        delay(100);
        attempts++;
    }

    if (DEBUG_MODE) {
        Serial.println("\n=== ESP32 WROVER Initialization ===");
        Serial.printf("SDK Version: %s\n", ESP.getSdkVersion());
        Serial.printf("Free Heap: %d\n", ESP.getFreeHeap());
    }

    delay(1000); // Give serial connection time to settle
    Serial.println("\nInitializing system...");

    // Start with RED LED to indicate booting
    pinMode(RED, OUTPUT);
    pinMode(GREEN, OUTPUT);
    pinMode(LOCK, OUTPUT);
    digitalWrite(RED, HIGH);
    digitalWrite(GREEN, LOW);
    digitalWrite(LOCK, LOW);

    // PSRAM verification
    if (checkPsram()) {
        bootStatus.psramInit = true;
        Serial.println("PSRAM initialized successfully");
    } else {
        Serial.println("PSRAM initialization failed!");
        blinkError(3);
        ESP.restart();
    }

    // Camera initialization with retry
    int cameraAttempts = 0;
    while (!bootStatus.cameraInit && cameraAttempts < 3) {
        if (initCamera()) {
            bootStatus.cameraInit = true;
            Serial.println("Camera initialized successfully");
        } else {
            Serial.printf("Camera init attempt %d failed\n", cameraAttempts + 1);
            blinkError(2);
            delay(500);
            cameraAttempts++;
        }
    }

    if (!bootStatus.cameraInit) {
        Serial.println("Camera initialization failed!");
        failBoot();
    }

    // Improved WiFi connection with retry mechanism
    int wifi_retry = 0;
    WiFi.begin(ssid, password);
    while (WiFi.status() != WL_CONNECTED && wifi_retry < BOOT_RETRY_COUNT) {
        delay(WIFI_RETRY_DELAY);
        Serial.print(".");
        wifi_retry++;
        if (wifi_retry == BOOT_RETRY_COUNT) {
            WiFi.begin(ssid, password); // Retry connection
            wifi_retry = 0;
        }
    }

    // Add power stability check
    pinMode(VOLTAGE_PIN, INPUT);
    int voltage = analogRead(VOLTAGE_PIN);
    // Convert ADC reading to voltage (assuming 3.3V reference and 12-bit ADC)
    voltage = map(voltage, 0, 4095, 0, 3300);
    
    if (voltage < MIN_VOLTAGE) {
        Serial.printf("Warning: Low voltage detected: %dmV\n", voltage);
        blinkError(4);  // Visual indication
    }

    // WiFi initialization with timeout
    WiFi.begin(ssid, password);
    unsigned long wifiStart = millis();
    
    while (WiFi.status() != WL_CONNECTED && 
           (millis() - wifiStart) < BOOT_TIMEOUT) {
        digitalWrite(RED, !digitalRead(RED));  // Blink while connecting
        delay(BOOT_CHECK_INTERVAL);
        Serial.print(".");
    }

    if (WiFi.status() == WL_CONNECTED) {
        bootStatus.wifiInit = true;
        Serial.printf("\nWiFi connected, IP: %s\n", WiFi.localIP().toString().c_str());
    } else {
        Serial.println("\nWiFi connection failed!");
        failBoot();
    }

    // Add after WiFi initialization
    WiFi.setSleep(true);  // Enable modem sleep
    WiFi.setTxPower(WIFI_POWER_MINUS_1dBm);  // Reduce TX power

    // Final boot verification
    if (verifyBoot()) {
        digitalWrite(RED, LOW);
        digitalWrite(GREEN, HIGH);
        Serial.println("Boot sequence completed successfully");
    }

    // Final setup completion indication
    digitalWrite(GREEN, HIGH);
    digitalWrite(RED, LOW);
    Serial.println("Setup completed successfully");
}

// Add WiFi event handler
void WiFiEventHandler(WiFiEvent_t event) {
  switch(event) {
    case SYSTEM_EVENT_STA_DISCONNECTED:
      Serial.println("WiFi connection lost");
      digitalWrite(RED, HIGH);
      digitalWrite(GREEN, LOW);
      WiFi.begin(ssid, password);
      break;
    case SYSTEM_EVENT_STA_GOT_IP:
      Serial.println("WiFi reconnected");
      digitalWrite(RED, LOW);
      digitalWrite(GREEN, HIGH);
      break;
    default:
      break;
  }
}

void loop() {
  esp_task_wdt_reset(); // Reset watchdog timer

  static unsigned long lastDiagnostic = 0;
  unsigned long currentMillis = millis();

  // Print diagnostics every 5 seconds in debug mode
  if (DEBUG_MODE && (currentMillis - lastDiagnostic >= 5000)) {
    printDiagnostics();
    lastDiagnostic = currentMillis;
  }

  // Add WiFi connection monitoring
  if(WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi connection lost, attempting reconnection...");
    WiFi.begin(ssid, password);
    delay(5000);
  }

  // Add error checking for face detection
  if(matchFace == true && openLock == false) {
    Serial.println("\n=== Face Recognition Event ===");
    Serial.println("Face matched - Unlocking door");
    openLock = true;
    digitalWrite(LOCK, HIGH);
    digitalWrite(GREEN, HIGH);
    digitalWrite(RED, LOW);
    prevMillis = millis();
    Serial.print("UNLOCK DOOR");    
  }
  if (openLock == true && millis() - prevMillis > interval) {
    openLock = false;
    matchFace = false;
    digitalWrite(LOCK, LOW);
    digitalWrite(GREEN, LOW);
    digitalWrite(RED, HIGH);
    Serial.print("LOCK DOOR");
  }
}

// Add these functions after setup()

void blinkError(int times) {
  for(int i = 0; i < times; i++) {
    digitalWrite(RED, HIGH);
    delay(200);
    digitalWrite(RED, LOW);
    delay(200);
  }
}

bool checkHardware() {
  bool status = true;
  
  if (DEBUG_MODE) {
    Serial.println("\nHardware Check:");
    Serial.printf("PSRAM: %s\n", psramFound() ? "OK" : "FAIL");
    Serial.printf("Camera: %s\n", esp_camera_sensor_get() ? "OK" : "FAIL");
  }

  // Check PSRAM
  if (!psramFound()) {
    Serial.println("PSRAM not found!");
    status = false;
  }

  // Check camera sensor
  sensor_t * s = esp_camera_sensor_get();
  if (!s) {
    Serial.println("Camera sensor not found!");
    status = false;
  }

  return status;
}

void printDiagnostics() {
  if (DEBUG_MODE) {
    Serial.printf("Free Heap: %d bytes\n", ESP.getFreeHeap());
    Serial.printf("WiFi Status: %d\n", WiFi.status());
    Serial.printf("Door Status: %s\n", openLock ? "UNLOCKED" : "LOCKED");
  }
}

bool initCamera() {
    camera_config_t config;
    config.ledc_channel = LEDC_CHANNEL_0;
    config.ledc_timer = LEDC_TIMER_0;
    config.pin_d0 = Y2_GPIO_NUM;
    config.pin_d1 = Y3_GPIO_NUM;
    config.pin_d2 = Y4_GPIO_NUM;
    config.pin_d3 = Y5_GPIO_NUM;
    config.pin_d4 = Y6_GPIO_NUM;
    config.pin_d5 = Y7_GPIO_NUM;
    config.pin_d6 = Y8_GPIO_NUM;
    config.pin_d7 = Y9_GPIO_NUM;
    config.pin_xclk = XCLK_GPIO_NUM;
    config.pin_pclk = PCLK_GPIO_NUM;
    config.pin_vsync = VSYNC_GPIO_NUM;
    config.pin_href = HREF_GPIO_NUM;
    config.pin_sscb_sda = SIOD_GPIO_NUM;
    config.pin_sscb_scl = SIOC_GPIO_NUM;
    config.pin_pwdn = PWDN_GPIO_NUM;
    config.pin_reset = RESET_GPIO_NUM;
    config.xclk_freq_hz = 20000000;
    config.pixel_format = PIXFORMAT_JPEG;

    if(psramFound()){
        config.frame_size = FRAMESIZE_UXGA;
        config.jpeg_quality = 10;
        config.fb_count = 2;
    } else {
        config.frame_size = FRAMESIZE_SVGA;
        config.jpeg_quality = 12;
        config.fb_count = 1;
    }

    esp_err_t err = esp_camera_init(&config);
    return (err == ESP_OK);
}

bool verifyBoot() {
    return (bootStatus.psramInit && 
            bootStatus.cameraInit && 
            bootStatus.wifiInit);
}

void failBoot() {
    Serial.printf("Boot failed after %lums\n", millis() - bootStatus.bootStart);
    blinkError(5);  // 5 blinks indicates boot failure
    delay(1000);
    ESP.restart();
}

bool checkPsram() {
    if(psramFound()) {
        size_t psram_size = ESP.getPsramSize();
        Serial.printf("PSRAM found and available. Size: %d bytes\n", psram_size);
        return true;
    } else {
        Serial.println("No PSRAM found or not properly configured!");
        return false;
    }
}