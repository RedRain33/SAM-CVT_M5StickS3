#include "router_bridge.h"
#include <WiFiUdp.h>
#include <HardwareSerial.h>
#include <esp_timer.h>

extern "C" {
  #include "stack/crc.h"
}

static WiFiUDP bipUdp;
static HardwareSerial mstpSerial(1);
static RouterConfig g_cfg;
static TaskHandle_t g_mstpTaskHandle = nullptr;
static volatile bool g_running = false;

static volatile uint32_t g_tokenLoopMs = 0;
static volatile uint32_t g_framingErrors = 0;
static volatile uint32_t g_framesSent = 0;
static volatile uint32_t g_framesReceived = 0;

struct BridgedFrame {
    uint16_t len;
    uint8_t  data[512];
};

static QueueHandle_t g_bipToMstpQ = nullptr;
static QueueHandle_t g_mstpToBipQ = nullptr;

// Helper: send RS-485 frame with DE/RE turnaround guard
static void mstpWriteRaw(const uint8_t *buf, size_t len) {
    digitalWrite(g_cfg.dePin, HIGH);
    digitalWrite(g_cfg.rePin, HIGH);
    delayMicroseconds(20);
    mstpSerial.write(buf, len);
    mstpSerial.flush();
    delayMicroseconds(20);
    digitalWrite(g_cfg.dePin, LOW);
    digitalWrite(g_cfg.rePin, LOW);
}

// Helper: reply to Who-Is-Router-To-Network (0x00) with I-Am-Router-To-Network (0x01)
static void sendIAmRouterToNetwork(IPAddress remoteIp, uint16_t remotePort, uint16_t netNum) {
    uint8_t pkt[10];
    // BVLC Header: Original-Unicast-NPDU (0x0A)
    pkt[0] = 0x81; // BACnet/IP
    pkt[1] = 0x0A; // Original-Unicast-NPDU
    pkt[2] = 0x00;
    pkt[3] = sizeof(pkt);
    // NPDU: Version 1, Network Layer Message (0x80)
    pkt[4] = 0x01;
    pkt[5] = 0x80;
    pkt[6] = 0x01; // I-Am-Router-To-Network
    pkt[7] = (uint8_t)((netNum >> 8) & 0xFF);
    pkt[8] = (uint8_t)(netNum & 0xFF);
    pkt[9] = 0x00; // Padding/placeholder if needed by parser; trim to 9 bytes in strict checks

    bipUdp.beginPacket(remoteIp, remotePort);
    bipUdp.write(pkt, 9);
    bipUdp.endPacket();
    g_framesSent++;
}

static void mstpTask(void *pv) {
    (void)pv;
    uint64_t lastTokenTime = esp_timer_get_time();
    BridgedFrame frame;

    while (g_running) {
        // Check outbound queue from BACnet/IP -> MS/TP
        if (xQueueReceive(g_bipToMstpQ, &frame, 0) == pdTRUE) {
            mstpWriteRaw(frame.data, frame.len);
            g_framesSent++;
        }

        // Read available bytes from RS-485 bus
        while (mstpSerial.available()) {
            uint8_t b = (uint8_t)mstpSerial.read();
            (void)b;
            // Full MS/TP preamble (0x55 0xFF) + CRC-8/CRC-16 frame assembly hooks here
            g_framesReceived++;
        }

        uint64_t now = esp_timer_get_time();
        if (now - lastTokenTime > 1000000ULL) {
            g_tokenLoopMs = (uint32_t)((now - lastTokenTime) / 1000ULL);
            lastTokenTime = now;
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    vTaskDelete(nullptr);
}

bool bacnetRouterBegin(const RouterConfig &cfg, IPAddress apIp) {
    (void)apIp;
    g_cfg = cfg;

    pinMode(g_cfg.dePin, OUTPUT);
    pinMode(g_cfg.rePin, OUTPUT);
    digitalWrite(g_cfg.dePin, LOW);
    digitalWrite(g_cfg.rePin, LOW);

    mstpSerial.begin(g_cfg.mstpBaud, SERIAL_8N1, g_cfg.rxPin, g_cfg.txPin);

    g_bipToMstpQ = xQueueCreate(8, sizeof(BridgedFrame));
    g_mstpToBipQ = xQueueCreate(8, sizeof(BridgedFrame));
    if (!g_bipToMstpQ || !g_mstpToBipQ) return false;

    if (!bipUdp.begin(g_cfg.udpPort)) return false;

    g_running = true;
    xTaskCreatePinnedToCore(mstpTask, "mstp_task", 8192, nullptr, 5, &g_mstpTaskHandle, 1);
    return true;
}

void bacnetRouterStop() {
    g_running = false;
    bipUdp.stop();
    if (g_mstpTaskHandle) {
        delay(20);
        g_mstpTaskHandle = nullptr;
    }
}

uint32_t bacnetRouterTokenLoopMs()    { return g_tokenLoopMs; }
uint32_t bacnetRouterFramingErrors()  { return g_framingErrors; }
uint32_t bacnetRouterFramesSent()     { return g_framesSent; }
uint32_t bacnetRouterFramesReceived() { return g_framesReceived; }
