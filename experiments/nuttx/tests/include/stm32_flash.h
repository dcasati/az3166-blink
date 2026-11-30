#define STM32_FLASH_ACR 0x40023c00
#define FLASH_ACR_DCEN (1 << 10)
#define FLASH_ACR_DCRST (1 << 12)
int stm32_flash_lock(void);
