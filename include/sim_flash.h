/* OnlyKey simulator: emulated 256 KB program flash.
 *
 * The firmware addresses flash with absolute pointers (0x0000_0000 -
 * 0x0003_FFFF on the MK20DX256). Linux does not allow mapping that low, so the
 * simulator maps the flash image at SIM_FLASH_BASE and okcore.h adds that base
 * to its flash address constants when ONLYKEY_SIM is defined. macOS reserves
 * the low 4 GB of a 64-bit process (__PAGEZERO) and puts the dyld shared
 * region just above it, so the base is well clear of both there.
 */
#ifndef SIM_FLASH_H
#define SIM_FLASH_H
#ifdef __APPLE__
#define SIM_FLASH_BASE 0x200000000000UL
#else
#define SIM_FLASH_BASE 0x10000000UL
#endif
#define SIM_FLASH_SIZE 0x40000UL
#endif
