/* OnlyKey simulator: emulated 256 KB program flash.
 *
 * The firmware addresses flash with absolute pointers (0x0000_0000 -
 * 0x0003_FFFF on the MK20DX256). Linux does not allow mapping that low, so the
 * simulator maps the flash image at SIM_FLASH_BASE and okcore.h adds that base
 * to its flash address constants when ONLYKEY_SIM is defined.
 */
#ifndef SIM_FLASH_H
#define SIM_FLASH_H
#define SIM_FLASH_BASE 0x10000000UL
#define SIM_FLASH_SIZE 0x40000UL
#endif
