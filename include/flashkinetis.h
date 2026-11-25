/* OnlyKey simulator: Kinetis flash API over a file mapped at SIM_FLASH_BASE. */
#ifndef flashkinetis_h_
#define flashkinetis_h_
#include <stdint.h>
#include "sim_flash.h"
#define FLASH_SIZE 0x0003FFFF
#define FLASH_SECTOR_SIZE 0x800
int flashCheckSectorErased(unsigned long *address);
int flashEraseSector(unsigned long *address, bool allowFirstSector = false);
int flashProgramWord(unsigned long *address, unsigned long *data, bool allowFirstSector = false, bool overrideSafetyForConfig = false);
void flashSetFlexRAM(void);
unsigned long flashFirstEmptySector(void);
int flashSecurityLockBits(uint8_t newValueForFSEC = 0x44);
void flashEraseAll();
#endif
