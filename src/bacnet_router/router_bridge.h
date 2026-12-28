#pragma once
#include <Arduino.h>
#include <IPAddress.h>

struct RouterConfig {
    uint16_t udpPort = 47808;
    uint16_t bipNetwork = 10001;
    uint16_t mstpNetwork = 65001;
    uint8_t  mstpMac = 2;
    uint32_t mstpBaud = 38400;
    int      rxPin = 9;
    int      txPin = 10;
    int      dePin = 5;
    int      rePin = 6;
};

bool bacnetRouterBegin(const RouterConfig &cfg, IPAddress apIp);
void bacnetRouterStop();
uint32_t bacnetRouterTokenLoopMs();
uint32_t bacnetRouterFramingErrors();
uint32_t bacnetRouterFramesSent();
uint32_t bacnetRouterFramesReceived();
