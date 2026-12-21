#define HAS_TOUCHSCREEN 0
#define SCREEN_TOUCH_INT -1
#define TOUCH_I2C_PORT 0
#define TOUCH_SLAVE_ADDRESS 0x38 

#define USE_POWERSAVE
#define SLEEP_TIME 120

#define BUTTON_PIN 38

#define GPS_DEFAULT_NOT_PRESENT 0
#define GPS_RX_PIN 17
#define GPS_TX_PIN 18

// LoRa
#define USE_SX1262
//#define USE_SX1268

#define LORA_SCK 5
#define LORA_MISO 7
#define LORA_MOSI 6
#define LORA_CS 8

#define LORA_DIO0 -1 // a No connect on the SX1262 module
#define LORA_RESET 9
#define LORA_DIO1 21 // SX1262 IRQ
#define LORA_DIO2 16 // SX1262 BUSY
#define LORA_DIO3    

#define SX126X_CS LORA_CS 
#define SX126X_DIO1 LORA_DIO1
#define SX126X_BUSY LORA_DIO2
#define SX126X_RESET LORA_RESET

// Radio module is detected at boot (ATK_RADIO_AUTODETECT, see RadioInterface.cpp):
// - Ra-01SH (shipping Expand_LoRa-GPS module): crystal reference, module-internal
//   RF switch - no TCXO voltage, no RXEN/TXEN lines. Probed first.
// - E22-900M: TCXO powered from DIO3 at 1.8 V; RF switch per EBYTE wiring
//   option 2 - module TXEN tied to DIO2 (driven by the SX1262), module RXEN
//   MCU-driven on IO15 (HIGH during RX). Probed only when the crystal config
//   fails to start the chip clock.
// Do not define SX126X_DIO3_TCXO_VOLTAGE / SX126X_DIO2_AS_RF_SWITCH / SX126X_RXEN
// here: they would force one module's config onto both.
#define ATK_E22_TCXO_VOLTAGE 1.8
#define ATK_E22_RXEN_PIN 15

// SD card shares the LoRa SPI bus (FSCommon takes spiLock against the radio).
// These live as -D flags in platformio.ini, NOT here: device-ui's SdCard.h is
// processed before variant.h reaches its compilation units.
// (HAS_SDCARD, SPI_SCK/MISO/MOSI, SDCARD_CS, SD_SPI_FREQUENCY)

// Passive buzzer (BTB 33 / IO40)
#define PIN_BUZZER 40

// Vibration motor on the AW9523(0x59) expander: BTB 11 "PA14" = P14 = port 1
// bit 4, active high, on/off only (an I2C expander pin cannot be PWM'd).
#define ATK_VIBRA_AW9523_ADDR 0x59
#define ATK_VIBRA_AW9523_PIN 12

// Aggregated interrupt chain (Core SSOT §AW9523 INT 链): every keyboard /
// sensor interrupt line chains into AW9523(0x58), whose INTN drives IO4
// (RTC-capable). Any key press pulls IO4 low: the wake source for light sleep
// (KB_INT hook) and for deep sleep ext1. BOOT on IO38 is NOT RTC-capable.
#define KB_INT 4
#define ATK_AW9523_INT_WAKE 1
#define ATK_AW9523_INT_AGGREGATOR_ADDR 0x58
#define ATK_AW9523_HOST_ADDR 0x59
#define ATK_AW9523_KB_LEFT_ADDR 0x5A
#define ATK_AW9523_KB_RIGHT_ADDR 0x5B

// #define CUSTOM_TOUCH_DRIVER
//#define SX126X_MAX_POWER 22 // Max power of the RA-01SH is 22db
