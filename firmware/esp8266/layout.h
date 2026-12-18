#pragma once
#if SPI_FLASH_SIZE_MAP != 4
#error "Partition table requires flash map 4"
#endif
#define BSP_APP_SIZE 0x6a000
static const partition_item_t partitions[] = {
    {SYSTEM_PARTITION_BOOTLOADER, 0, 0x1000},
    {SYSTEM_PARTITION_OTA_1, 0x1000, BSP_APP_SIZE},
    {SYSTEM_PARTITION_OTA_2, 0x81000, BSP_APP_SIZE},
    {SYSTEM_PARTITION_RF_CAL, 0x3fb000, 0x1000},
    {SYSTEM_PARTITION_PHY_DATA, 0x3fc000, 0x1000},
    {SYSTEM_PARTITION_SYSTEM_PARAMETER, 0x3fd000, 0x3000}
};
