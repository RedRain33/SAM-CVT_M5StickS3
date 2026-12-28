// Updated with Gemini Helium to work on M5 Stick S3. This is my second attempt. I'm hoping by adding a wifi password this will allow it to work with my org's firewall settings (see line 27,28 for wifi details)
// Ardunino IDE Dependancies:
//Modbus-esp8266 by Alexander Emelianov.
//M5Unified
//M5GFX

#include <M5Unified.h>       // Replaces M5StickCPlus2.h
#include <WiFi.h>
#include <HardwareSerial.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <ModbusRTU.h>
#include <EEPROM.h>
#include <ESPmDNS.h>
#include "esp_system.h"
#include "src/bacnet_router/router_bridge.h"

uint8_t getCPUTemperature() {
  return (uint8_t)temperatureRead();
}

// Theme colors
#define BACKGROUND_COLOR 0x102D
#define TITLE_BAR_COLOR  0x42DF
#define TEXT_COLOR       0xFFFF
#define HIGHLIGHT_COLOR  0x27EC

// Access Point credentials (WPA2 requires >= 8 characters)
const char* ssid = "CWCVT-EB:6B";
const char* password = "ChangeMe123";
IPAddress apIP(192, 168, 142, 1);
IPAddress apGateway(192, 168, 142, 1);
IPAddress apSubnet(255, 255, 255, 0);
WiFiServer server(80);

// --- M5StickS3 RS485 Pin Mapping ---
// Grove port: Yellow = G9, White = G10
// Hat2-Bus spare GPIOs: G5, G6 (verify against your RS485 hat/wiring)
#define RX_PIN 9
#define TX_PIN 10
#define DE_PIN 5
#define RE_PIN 6

HardwareSerial RS485Serial(1);
ModbusRTU mb;
uint16_t modbusData[10];

// Menu
int menuIndex = 0;
String menuItems[] = {"- CWCVT:Wi-fi", "- BTCVT:Ble", "- Information"};

// MS/TP Stats (populated live by bacnet_router)
String mstpStatus = "Auto";
int mstpNetworkNumber = 65001;
uint32_t mstpTokenLoopTime = 0;
uint32_t mstpFramesSent = 0;
uint32_t mstpFramesReceived = 0;
uint32_t mstpFramingErrors = 0;

struct Settings {
  int bacnetIpPort = 47808;
  int bacnetNetworkNumber = 10001;
  int deviceObjectIdentifier = 27485;
  int busStartBaudRate = 38400;
  int modbusSlaveID = 1;
  int modbusRegisterAddress = 0;
  int modbusBaudRate = 9600;
  uint8_t padding[4096 - sizeof(int) * 7];
};

Settings settings;

// Forward declarations so setup() and handleClientRequests() see all helpers
void loadSettings();
void saveSettings();
String getFormValue(String request, String fieldName);
void updateMstpStats();
void serveDefaultPage(WiFiClient &client);
void serveModbusSettingsPage(WiFiClient &client);
void handleModbusSettingsUpdate(WiFiClient &client, String request);
void serveSettingsPage(WiFiClient &client);
void handleSettingsUpdate(WiFiClient &client, String request);
void enableAccessPoint();
void handleClientRequests();

// Speaker notes (Hz)
#define NOTE_E7  2637
#define NOTE_C7  2093
#define NOTE_G7  3136
#define NOTE_G6  1568

const int shortNote = 125;
const int longNote = 300;
const int shortPause = 50;
const int mediumPause = 100;
const int longPause = 200;

void playJingle() {
  M5.Speaker.tone(NOTE_E7, shortNote); delay(shortNote + shortPause);
  M5.Speaker.tone(NOTE_E7, shortNote); delay(shortNote + shortPause);
  M5.Speaker.tone(NOTE_E7, shortNote); delay(shortNote + mediumPause);
  M5.Speaker.tone(NOTE_C7, shortNote); delay(shortNote + mediumPause);
  M5.Speaker.tone(NOTE_E7, longNote);  delay(longNote + mediumPause);
  M5.Speaker.tone(NOTE_G7, longNote);  delay(longNote + longPause);
  delay(mediumPause);
  M5.Speaker.tone(NOTE_G6, longNote);  delay(longNote + mediumPause);
  M5.Speaker.stop();
}

void chirpBuzzer() {
  M5.Speaker.tone(2400, 50);
  delay(55);
}

// BLE variables
BLEServer *pServer = nullptr;
BLEService *pService = nullptr;
bool deviceConnected = false;

#define BLE_SERVICE_UUID        "4fafc201-1fb5-459e-8fcc-c5c9c331914b"
#define BLE_CHARACTERISTIC_UUID "beb5483e-36e1-4688-b7f5-ea07361b26a8"

class MyServerCallbacks: public BLEServerCallbacks {
  void onConnect(BLEServer* pServer) { deviceConnected = true; }
  void onDisconnect(BLEServer* pServer) { deviceConnected = false; }
};

void stopBLE() {
  BLEDevice::deinit();
  delay(500);
}

void startBLE() {
  BLEDevice::deinit(false);
  M5.Display.fillScreen(BACKGROUND_COLOR);
  M5.Display.fillRect(0, 0, M5.Display.width(), 30, TITLE_BAR_COLOR);
  M5.Display.setCursor(10, 5);
  M5.Display.setTextColor(0xAE3F);
  M5.Display.println("  Starting BT...");
  M5.Display.setTextColor(0xF965);
  M5.Display.println("\n\n Press B to Stop BT");
  M5.Display.println("   at any time...");
  M5.Display.setTextColor(TEXT_COLOR);
  delay(2000);

  if (!BLEDevice::getInitialized()) {
    BLEDevice::init("BTCVT-Ble");
  }

  pServer = BLEDevice::createServer();
  pServer->setCallbacks(new MyServerCallbacks());
  pService = pServer->createService(BLE_SERVICE_UUID);
  pService->start();

  BLEAdvertising *pAdvertising = BLEDevice::getAdvertising();
  pAdvertising->addServiceUUID(BLE_SERVICE_UUID);
  pAdvertising->setScanResponse(true);
  pAdvertising->setMinPreferred(0x06);
  pAdvertising->setMinPreferred(0x12);
  BLEDevice::startAdvertising();

  M5.Display.fillScreen(BACKGROUND_COLOR);
  M5.Display.fillRect(0, 0, M5.Display.width(), 30, TITLE_BAR_COLOR);
  M5.Display.setCursor(10, 5);
  M5.Display.setTextColor(0xAE3F);
  M5.Display.println("  Bluetooth Mode");
  M5.Display.setCursor(10, 40);
  M5.Display.setTextColor(TEXT_COLOR);
  M5.Display.print(" NODE: ");
  M5.Display.setTextColor(0x42DF);
  M5.Display.println("BTCVT-Ble");
  M5.Display.setCursor(10, 60);
  M5.Display.setTextColor(TEXT_COLOR);
  M5.Display.print(" STATUS: ");
  M5.Display.setTextColor(0x27E9);
  M5.Display.println("Live");
  M5.Display.setTextColor(TEXT_COLOR);
  M5.Display.println("\n Use your JCI CWA");
  M5.Display.println("  App to connect..");

  while (true) {
    M5.update();
    if (M5.BtnB.wasPressed()) {
      M5.Speaker.tone(1000, 200);
      M5.Display.fillScreen(BACKGROUND_COLOR);
      M5.Display.setCursor(10, 50);
      M5.Display.setTextColor(0xF965);
      M5.Display.println("   Stopping BT...");
      M5.Display.setTextColor(TEXT_COLOR);
      BLEDevice::stopAdvertising();
      stopBLE();
      delay(1000);
      break;
    }
    delay(10);
  }
}

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Speaker.setVolume(128);

  M5.Display.setRotation(1);
  M5.Display.fillScreen(BACKGROUND_COLOR);
  M5.Display.setTextSize(2);
  M5.Display.setTextColor(0x42DF);

  EEPROM.begin(sizeof(Settings));
  loadSettings();

  // Disabled so bacnet_router has exclusive control of HardwareSerial(1) (G9/G10/G5/G6)
  // RS485Serial.begin(settings.modbusBaudRate > 0 ? settings.modbusBaudRate : 9600,
  //                   SERIAL_8N1, RX_PIN, TX_PIN);
  // mb.begin(&RS485Serial, DE_PIN, RE_PIN);

  BLEDevice::deinit(true);

  M5.Display.setTextSize(3);
  playJingle();

  M5.Display.setTextColor(0xAE3F);
  M5.Display.setTextDatum(MC_DATUM);
  M5.Display.drawString("JCI", M5.Display.width() / 2, M5.Display.height() / 3);
  M5.Display.setTextColor(0x2FED);
  M5.Display.drawString("C W C V T", M5.Display.width() / 2, (M5.Display.height() / 3) * 2);
  M5.Display.setTextDatum(TL_DATUM);
  delay(3000);

  M5.Display.fillScreen(BACKGROUND_COLOR);
  M5.Display.setTextColor(TEXT_COLOR);
  M5.Display.setTextSize(2);

  displayMenu();
}

void loop() {
  M5.update();
  M5.Display.setTextFont(3);

  int batteryVoltage = M5.Power.getBatteryVoltage();
  float batteryPercentage = constrain((batteryVoltage - 3300) / (4200.0 - 3300.0) * 100.0, 0, 100);

  M5.Display.fillRect(M5.Display.width() - 60, M5.Display.height() - 20, 60, 20, 0x3145);
  uint16_t batteryColor = (batteryPercentage <= 25) ? TFT_RED :
  (batteryPercentage <= 75) ? TFT_YELLOW : TFT_GREEN;

  M5.Display.setCursor(M5.Display.width() - 50, M5.Display.height() - 20);
  M5.Display.setTextColor(batteryColor);
  M5.Display.printf("%.0f%%", batteryPercentage);

  updateMstpStats();

  if (M5.BtnB.wasClicked()) {
    menuIndex = (menuIndex + 1) % 3;
    M5.Speaker.tone(1000, 120);
    displayMenu();
  }
  if (M5.BtnB.wasHold()) {
    menuIndex = (menuIndex - 1 + 3) % 3;
    M5.Speaker.tone(1200, 120);
    displayMenu();
  }
  if (M5.BtnA.wasPressed()) {
    chirpBuzzer();
    M5.Speaker.tone(2000, 100);
    selectMenuItem();
  }

  if (menuIndex == 0 && WiFi.getMode() == WIFI_AP) {
    handleClientRequests();
  }
}

void updateMstpStats() {
  mstpNetworkNumber = 65001; // MS/TP default network number
  mstpTokenLoopTime = bacnetRouterTokenLoopMs();
  mstpFramesSent = bacnetRouterFramesSent();
  mstpFramesReceived = bacnetRouterFramesReceived();
  mstpFramingErrors = bacnetRouterFramingErrors();

  if (WiFi.getMode() != WIFI_AP) {
    mstpStatus = "Auto";
  } else if (mstpFramesReceived > 0 && mstpTokenLoopTime > 0 && mstpTokenLoopTime < 1000) {
    mstpStatus = "Live";
  } else {
    mstpStatus = "Sole";
  }
}

void displayMenu() {
  M5.Display.fillScreen(BACKGROUND_COLOR);
  M5.Display.fillRect(0, 0, M5.Display.width(), 30, TITLE_BAR_COLOR);
  M5.Display.setCursor(10, 5);
  M5.Display.setTextColor(0xAE3F);
  M5.Display.println("    Home Page");

  for (int i = 0; i < 3; i++) {
    M5.Display.setTextColor(i == menuIndex ? HIGHLIGHT_COLOR : TEXT_COLOR);
    M5.Display.setCursor(20, 40 + i * 20);
    M5.Display.println(menuItems[i]);
  }
}

void selectMenuItem() {
  M5.Display.fillScreen(BACKGROUND_COLOR);
  M5.Display.setCursor(10, 10);
  M5.Display.setTextColor(TEXT_COLOR);

  switch (menuIndex) {
    case 0:
      enableAccessPoint();
      break;
    case 1:
      startBLE();
      break;
    case 2: {
      int batteryVoltage = M5.Power.getBatteryVoltage();
      M5.Display.fillScreen(BACKGROUND_COLOR);
      M5.Display.fillRect(0, 0, M5.Display.width(), 30, TITLE_BAR_COLOR);
      M5.Display.setTextColor(0xAE3F);
      M5.Display.println("   Device info");
      M5.Display.setTextColor(TEXT_COLOR);
      M5.Display.print(" SW: "); M5.Display.setTextColor(0x42DF); M5.Display.println("Ver2.4");
      M5.Display.setTextColor(TEXT_COLOR);
      M5.Display.print(" HW: "); M5.Display.setTextColor(0x42DF); M5.Display.println("M5StickS3");
      M5.Display.setTextColor(TEXT_COLOR);
      M5.Display.print(" CPU TEMP(C): "); M5.Display.setTextColor(0x42DF); M5.Display.println(getCPUTemperature());
      M5.Display.setTextColor(TEXT_COLOR);
      M5.Display.print(" Battery: "); M5.Display.setTextColor(0x42DF); M5.Display.printf("%d mV\n", batteryVoltage);

      unsigned long uptime = millis() / 1000;
      M5.Display.setTextColor(TEXT_COLOR);
      M5.Display.print(" Uptime: ");
      M5.Display.setTextColor(0x42DF);
      M5.Display.printf("%02lu:%02lu:%02lu\n", uptime / 3600, (uptime % 3600) / 60, uptime % 60);
      delay(5000);
      break;
    }
  }
  displayMenu();
}

void drawWiFiSignalIndicator() {
  if (WiFi.status() == WL_CONNECTED) {
    long rssi = WiFi.RSSI();
    int squareX = M5.Display.width() - 20;
    int squareY = M5.Display.height() - 20;
    int squareSize = 17;
    uint16_t signalColor = (rssi > -50) ? TFT_GREEN :
    (rssi > -70) ? TFT_YELLOW : TFT_RED;
    M5.Display.fillRect(squareX, squareY, squareSize, squareSize, signalColor);
  }
}

void enableAccessPoint() {
  M5.Display.fillScreen(BACKGROUND_COLOR);
  M5.Display.fillRect(0, 0, M5.Display.width(), 30, TITLE_BAR_COLOR);
  M5.Display.setCursor(10, 5);
  M5.Display.setTextColor(0xAE3F);
  M5.Display.println("   Starting AP...");
  M5.Display.setTextColor(0xF965);
  M5.Display.println("\n\n Press B to Stop AP");
  M5.Display.println("   at any time...");
  delay(2000);

  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(apIP, apGateway, apSubnet);
  WiFi.softAP(ssid, password);
  MDNS.begin("Mapgwy");
  IPAddress IP = WiFi.softAPIP();
  server.begin();

  RouterConfig rcfg;
  rcfg.udpPort     = (uint16_t)(settings.bacnetIpPort > 0 ? settings.bacnetIpPort : 47808);
  rcfg.bipNetwork  = (uint16_t)(settings.bacnetNetworkNumber > 0 ? settings.bacnetNetworkNumber : 10001);
  rcfg.mstpNetwork = 65001;
  rcfg.mstpMac     = 2;
  rcfg.mstpBaud    = (uint32_t)(settings.busStartBaudRate > 0 ? settings.busStartBaudRate : 38400);
  rcfg.rxPin       = RX_PIN;
  rcfg.txPin       = TX_PIN;
  rcfg.dePin       = DE_PIN;
  rcfg.rePin       = RE_PIN;

  bool routerOk = bacnetRouterBegin(rcfg, IP);

  M5.Display.fillScreen(BACKGROUND_COLOR);
  M5.Display.fillRect(0, 0, M5.Display.width(), 30, TITLE_BAR_COLOR);
  M5.Display.setCursor(10, 5);
  M5.Display.setTextColor(0xAE3F);
  M5.Display.println("  Wi-fi AP Router");

  M5.Display.setCursor(10, 35);
  M5.Display.setTextColor(TEXT_COLOR); M5.Display.print("SSID: "); M5.Display.setTextColor(0xF19F); M5.Display.println(ssid);
  M5.Display.setCursor(10, 55);
  M5.Display.setTextColor(TEXT_COLOR); M5.Display.print("PASS: "); M5.Display.setTextColor(0xF19F); M5.Display.println(password);
  M5.Display.setCursor(10, 75);
  M5.Display.setTextColor(TEXT_COLOR); M5.Display.print("HTTP: "); M5.Display.setTextColor(0x419F); M5.Display.println("Mapgwy.local");
  M5.Display.setCursor(10, 95);
  M5.Display.setTextColor(TEXT_COLOR); M5.Display.print(" IP:  "); M5.Display.setTextColor(0xF7E3); M5.Display.println(IP);
  M5.Display.setCursor(10, 115);
  M5.Display.setTextColor(TEXT_COLOR); M5.Display.print("STAT: ");
  M5.Display.setTextColor(routerOk ? 0x27E9 : TFT_RED);
  M5.Display.println(routerOk ? "Live (P80/47808)" : "Router Err");
  drawWiFiSignalIndicator();

  while (true) {
    M5.update();
    if (M5.BtnB.wasPressed()) {
      M5.Speaker.tone(1000, 200);
      M5.Display.fillScreen(BACKGROUND_COLOR);
      M5.Display.setCursor(10, 50);
      M5.Display.setTextColor(0xF965);
      M5.Display.println("   Stopping AP...");
      bacnetRouterStop();
      WiFi.softAPdisconnect(true);
      delay(1000);
      break;
    }
    handleClientRequests();
  }
}

void handleClientRequests() {
  WiFiClient client = server.available();
  if (client) {
    String request = client.readStringUntil('\r');
    client.flush();

    if (request.indexOf("GET /modbus-settings") >= 0) {
      serveModbusSettingsPage(client);
    } else if (request.indexOf("POST /update-modbus-settings") >= 0) {
      handleModbusSettingsUpdate(client, request);
    } else if (request.indexOf("GET /settings") >= 0) {
      serveSettingsPage(client);
    } else if (request.indexOf("POST /update-settings") >= 0) {
      handleSettingsUpdate(client, request);
    } else {
      serveDefaultPage(client);
    }

    delay(10);
    client.stop();
  }
}

void serveDefaultPage(WiFiClient &client) {
  updateMstpStats();

  client.println("HTTP/1.1 200 OK");
  client.println("Content-Type: text/html");
  client.println("Connection: close");
  client.println();
  client.println("<!DOCTYPE HTML><html><head>");
  client.println("<title>HVAC Controller Data</title>");
  client.println("<meta name='viewport' content='width=device-width, initial-scale=1.0'>");
  client.println("<style>");
  client.println("body { font-family: Arial, sans-serif; background-color: #f4f4f4; color: #333; margin: 0; padding: 0; }");
  client.println(".container { max-width: 800px; margin: 20px auto; padding: 20px; background: white; border-radius: 10px; box-shadow: 0 4px 8px rgba(0, 0, 0, 0.1); }");
  client.println("h1 { color: #007BFF; text-align: center; margin-bottom: 20px; }");
  client.println("h2 { color: #0056b3; margin-top: 20px; }");
  client.println(".card { background: #ffffff; border: 1px solid #ddd; border-radius: 8px; padding: 15px; margin-bottom: 20px; }");
  client.println("button { background-color: #007BFF; color: white; border: none; padding: 10px 20px; border-radius: 5px; cursor: pointer; font-size: 16px; width: 100%; }");
  client.println("ul { list-style-type: none; padding: 0; }");
  client.println("li { background: #e9f2ff; margin: 5px 0; padding: 10px; border-radius: 5px; }");
  client.println("a { color: #007BFF; text-decoration: none; font-weight: bold; display: block; margin-top: 10px; }");
  client.println("</style>");
  client.println("<script>function refreshPage() { location.reload(); }</script>");
  client.println("</head><body><div class='container'>");
  client.println("<h1>HVAC Controller Data</h1>");
  client.println("<button onclick='refreshPage()'>Refresh Data</button>");

  client.println("<div class='card'><h2>Modbus Register Values</h2><ul>");
  for (int i = 0; i < 10; i++) {
    client.printf("<li><strong>Register %d:</strong> %u</li>", i, modbusData[i]);
  }
  client.println("</ul></div>");

  client.println("<div class='card'><h2>MS/TP Statistics</h2><ul>");
  client.printf("<li><strong>Status:</strong> %s</li>", mstpStatus.c_str());
  client.printf("<li><strong>Network Number:</strong> %d</li>", mstpNetworkNumber);
  client.printf("<li><strong>Token Loop Time:</strong> %lu ms</li>", (unsigned long)mstpTokenLoopTime);
  client.printf("<li><strong>Frames Sent:</strong> %lu</li>", (unsigned long)mstpFramesSent);
  client.printf("<li><strong>Frames Received:</strong> %lu</li>", (unsigned long)mstpFramesReceived);
  client.printf("<li><strong>Framing Errors:</strong> %lu</li>", (unsigned long)mstpFramingErrors);
  client.println("</ul></div>");

  client.println("<div class='card'><h2>Configuration</h2>");
  client.println("<a href='/modbus-settings'>Configure Modbus Settings</a>");
  client.println("<a href='/settings'>Configure BACnet and MS/TP Settings</a>");
  client.println("</div></div></body></html>");
}

void serveModbusSettingsPage(WiFiClient &client) {
  client.println("HTTP/1.1 200 OK");
  client.println("Content-Type: text/html");
  client.println("Connection: close");
  client.println();
  client.println("<!DOCTYPE HTML><html><head><title>Modbus Settings</title>");
  client.println("<meta name='viewport' content='width=device-width, initial-scale=1.0'>");
  client.println("</head><body><h1>Modbus Settings</h1>");
  client.println("<form method='POST' action='/update-modbus-settings'>");
  client.printf("Slave ID: <input type='number' name='modbusSlaveID' value='%d'><br>", settings.modbusSlaveID);
  client.printf("Register Address: <input type='number' name='modbusRegisterAddress' value='%d'><br>", settings.modbusRegisterAddress);
  client.printf("Baud Rate: <input type='number' name='modbusBaudRate' value='%d'><br>", settings.modbusBaudRate);
  client.println("<input type='submit' value='Save'>");
  client.println("</form><a href='/'>Back to Home</a></body></html>");
}

void handleModbusSettingsUpdate(WiFiClient &client, String request) {
  settings.modbusSlaveID = getFormValue(request, "modbusSlaveID").toInt();
  settings.modbusRegisterAddress = getFormValue(request, "modbusRegisterAddress").toInt();
  settings.modbusBaudRate = getFormValue(request, "modbusBaudRate").toInt();
  saveSettings();

  // Disabled so bacnet_router has exclusive control of HardwareSerial(1) (G9/G10/G5/G6)
  // RS485Serial.begin(settings.modbusBaudRate > 0 ? settings.modbusBaudRate : 9600,
  //                   SERIAL_8N1, RX_PIN, TX_PIN);
  // mb.begin(&RS485Serial, DE_PIN, RE_PIN);

  client.println("HTTP/1.1 303 See Other");
  client.println("Location: /modbus-settings");
  client.println();
}

void serveSettingsPage(WiFiClient &client) {
  client.println("HTTP/1.1 200 OK");
  client.println("Content-Type: text/html");
  client.println("Connection: close");
  client.println();
  client.println("<!DOCTYPE HTML><html><head><title>BACnet and MS/TP Settings</title>");
  client.println("<meta name='viewport' content='width=device-width, initial-scale=1.0'>");
  client.println("</head><body><h1>BACnet and MS/TP Settings</h1>");
  client.println("<form method='POST' action='/update-settings'>");
  client.printf("BACnet IP Port: <input type='number' name='bacnetIpPort' value='%d'><br>", settings.bacnetIpPort);
  client.printf("BACnet Network Number: <input type='number' name='bacnetNetworkNumber' value='%d'><br>", settings.bacnetNetworkNumber);
  client.printf("Device Object Identifier: <input type='number' name='deviceObjectIdentifier' value='%d'><br>", settings.deviceObjectIdentifier);
  client.printf("Bus Start Baud Rate: <input type='number' name='busStartBaudRate' value='%d'><br>", settings.busStartBaudRate);
  client.println("<input type='submit' value='Save'>");
  client.println("</form><a href='/'>Back to Home</a></body></html>");
}

void handleSettingsUpdate(WiFiClient &client, String request) {
  settings.bacnetIpPort = getFormValue(request, "bacnetIpPort").toInt();
  settings.bacnetNetworkNumber = getFormValue(request, "bacnetNetworkNumber").toInt();
  settings.deviceObjectIdentifier = getFormValue(request, "deviceObjectIdentifier").toInt();
  settings.busStartBaudRate = getFormValue(request, "busStartBaudRate").toInt();
  saveSettings();

  client.println("HTTP/1.1 303 See Other");
  client.println("Location: /settings");
  client.println();
}

String getFormValue(String request, String fieldName) {
  int startIndex = request.indexOf(fieldName + "=");
  if (startIndex < 0) return "";
  startIndex += fieldName.length() + 1;
  int endIndex = request.indexOf("&", startIndex);
  if (endIndex < 0) endIndex = request.length();
  return request.substring(startIndex, endIndex);
}

void loadSettings() {
  EEPROM.get(0, settings);
}

void saveSettings() {
  EEPROM.put(0, settings);
  EEPROM.commit();
}
