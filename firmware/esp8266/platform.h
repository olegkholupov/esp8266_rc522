#pragma once
#include "hal/reader.h"
#include "rfid_config.h"
int esp_indicator(int on);
void esp_reader_init(reader_bus *bus,const rfid_config_v1 *settings);
