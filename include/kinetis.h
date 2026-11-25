/* OnlyKey simulator: the few Kinetis K20 registers the firmware touches. */
#ifndef SIM_KINETIS_H
#define SIM_KINETIS_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Flash security byte, latched from flash config field 0x40C at "reset". */
extern volatile uint8_t sim_fsec;
#define FTFL_FSEC sim_fsec

/* Flash command registers: writes are ignored, CCIF always reads as ready. */
extern volatile uint8_t sim_dummy_reg8;
#define FTFL_FSTAT sim_dummy_reg8
#define FTFL_FCCOB0 sim_dummy_reg8
#define FTFL_FCCOB1 sim_dummy_reg8
#define FTFL_FCCOB2 sim_dummy_reg8
#define FTFL_FCCOB3 sim_dummy_reg8
#define FTFL_FCCOB4 sim_dummy_reg8
#define FTFL_FCCOB5 sim_dummy_reg8
#define FTFL_FCCOB6 sim_dummy_reg8
#define FTFL_FCCOB7 sim_dummy_reg8
#define FTFL_FSTAT_CCIF 0x80
#define FTFL_STAT_CCIF 0x80

/* Unique chip ID, per simulated device (stored in the state directory). */
extern uint32_t sim_uid[4];
#define SIM_UIDH (sim_uid[0])
#define SIM_UIDMH (sim_uid[1])
#define SIM_UIDML (sim_uid[2])
#define SIM_UIDL (sim_uid[3])
/* PINID 9 = MK20 BGA package (both OnlyKey and OnlyKey DUO). */
extern uint32_t sim_sdid;
#define SIM_SDID (sim_sdid)

extern volatile uint32_t sim_dummy_reg32;
#define PORTB_PCR0 sim_dummy_reg32
#define PORTB_PCR1 sim_dummy_reg32
#define PORTB_PCR17 sim_dummy_reg32
#define PORTC_PCR0 sim_dummy_reg32
#define PORTC_PCR1 sim_dummy_reg32
#define PORTC_PCR2 sim_dummy_reg32
#define PORTC_PCR4 sim_dummy_reg32
#define PORTD_PCR1 sim_dummy_reg32
#define PORTD_PCR6 sim_dummy_reg32
#define CORE_PIN1_CONFIG sim_dummy_reg32
#define CORE_PIN10_CONFIG sim_dummy_reg32
#define CORE_PIN14_CONFIG sim_dummy_reg32
#define CORE_PIN15_CONFIG sim_dummy_reg32
#define CORE_PIN16_CONFIG sim_dummy_reg32
#define CORE_PIN17_CONFIG sim_dummy_reg32
#define CORE_PIN21_CONFIG sim_dummy_reg32
#define CORE_PIN22_CONFIG sim_dummy_reg32
#define CORE_PIN23_CONFIG sim_dummy_reg32
#define PORT_PCR_MUX(n) ((uint32_t)(((n) & 7) << 8))
#define PORT_PCR_PE ((uint32_t)0x02)
#define PORT_PCR_PS ((uint32_t)0x01)
#define PORT_PCR_SRE ((uint32_t)0x04)
#define PORT_PCR_DSE ((uint32_t)0x40)

#ifdef __cplusplus
}
#endif
#endif
