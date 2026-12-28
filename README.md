# SAM-CVT_M5StickS3

M5StickS3 (ESP32-S3) port of the CWCVT wireless HVAC gateway.

## Current Features
- M5Unified display & button UI
- WPA2-protected Wi-Fi AP (\`192.168.142.1\`, mDNS \`Mapgwy.local\`)
- ModbusRTU RS-485 setup (RX: G9, TX: G10, DE: G5, RE: G6)
- In progress: BACnet/IP (UDP 47808) <-> MS/TP routing engine (\`bacnet-stack\`)
