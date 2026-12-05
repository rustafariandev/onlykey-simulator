/* OnlyKey simulator: emulated hardware.
 *
 *  - program flash (256 KB) and EEPROM (2 KB): files in the state directory,
 *    mapped MAP_SHARED so every write is persistent
 *  - chip unique ID: random per state directory
 *  - clock, delays, analog and touch inputs, the RGB LED
 *  - CPU reset: re-executes the simulator binary
 */
#include <Arduino.h>
#include <EEPROM.h>
#include "Time.h"
#include <T3MacLib.h>
#include <flashkinetis.h>

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <sched.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <pthread/qos.h>
#endif

#include "sim.h"

/* ---------------------------------------------------------------- state */

volatile uint8_t sim_fsec;
volatile uint8_t sim_dummy_reg8;
volatile uint32_t sim_dummy_reg32;
uint32_t sim_uid[4];
uint32_t sim_sdid = 0x9; /* PINID 9: BGA package */
int sim_debug_serial = 0;

/* Serial is defined in the sketch (OnlyKey.ino). */

static uint8_t *flash_mem; /* == SIM_FLASH_BASE */
static uint8_t *eeprom_mem;
static struct timespec boot_time;

static uint8_t *map_state_file(const char *dir, const char *name, size_t size, void *fixed_addr, bool *created) {
    char path[4096];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) sim_die("open %s: %s", path, strerror(errno));
    struct stat st;
    if (fstat(fd, &st) < 0) sim_die("stat %s: %s", path, strerror(errno));
    *created = st.st_size == 0;
    if ((size_t)st.st_size != size) {
        if (!*created) sim_die("%s has size %lld, expected %zu", path, (long long)st.st_size, size);
        if (ftruncate(fd, size) < 0) sim_die("truncate %s: %s", path, strerror(errno));
    }
    int flags = MAP_SHARED;
#ifdef MAP_FIXED_NOREPLACE
    if (fixed_addr) flags |= MAP_FIXED_NOREPLACE;
#endif
    /* Elsewhere the address is a hint, which the kernel takes when the range
     * is free; the check below catches the case where it is not. */
    void *p = mmap(fixed_addr, size, PROT_READ | PROT_WRITE, flags, fd, 0);
    if (p == MAP_FAILED) sim_die("mmap %s: %s", path, strerror(errno));
    if (fixed_addr && p != fixed_addr) sim_die("mmap %s: could not map at %p", path, fixed_addr);
    close(fd);
    if (*created) memset(p, 0xFF, size); /* erased flash / blank EEPROM */
    return (uint8_t *)p;
}

void sim_hal_init(const char *state_dir) {
    clock_gettime(CLOCK_MONOTONIC, &boot_time);
    if (mkdir(state_dir, 0700) < 0 && errno != EEXIST) sim_die("mkdir %s: %s", state_dir, strerror(errno));

    bool created;
    flash_mem = map_state_file(state_dir, "flash.bin", SIM_FLASH_SIZE, (void *)SIM_FLASH_BASE, &created);
    if (created) {
        /* Fill the firmware region (0x6060 - 0x3A05F) with this binary's
         * contents, so the firmware integrity hash depends on the build. */
        int fd = open(sim_self_exe(), O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            ssize_t n = read(fd, flash_mem + 0x6060, 0x3A060 - 0x6060);
            (void)n;
            close(fd);
        }
        sim_log("created new device state in %s", state_dir);
    }
    eeprom_mem = map_state_file(state_dir, "eeprom.bin", EEPROM_SIZE, NULL, &created);
    if (eeprom_mem[0] == 1) {
        /* EEPROM 0 = 1: the firmware asked for the bootloader (full-wipe
         * factory reset, or "load firmware"). There is no bootloader here;
         * treat it as a completed firmware load of this build. */
        sim_log("bootloader requested: simulating a firmware reload");
        eeprom_mem[0] = 0;
        eeprom_mem[1] = 0;
    }

    bool id_created;
    uint8_t *id = map_state_file(state_dir, "chipid.bin", 4096, NULL, &id_created);
    if (id_created) {
        if (!sim_random(id, 16)) sim_die("no random bytes for the chip ID");
        msync(id, 4096, MS_SYNC);
    }
    memcpy(sim_uid, id, 16);
    munmap(id, 4096);

    /* FTFL_FSEC is loaded from the flash configuration field at reset. */
    sim_fsec = flash_mem[0x40C];
}

const char *sim_self_exe(void) {
#ifdef __APPLE__
    static char path[4096];
    if (!path[0]) {
        uint32_t size = sizeof path;
        if (_NSGetExecutablePath(path, &size) != 0) sim_die("executable path too long");
    }
    return path;
#else
    return "/proc/self/exe";
#endif
}

int sim_random(void *buf, size_t len) {
    /* getentropy: Linux (glibc 2.25+) and macOS; at most 256 bytes a call. */
    uint8_t *p = (uint8_t *)buf;
    while (len) {
        size_t n = len < 256 ? len : 256;
        if (getentropy(p, n) != 0) return 0;
        p += n;
        len -= n;
    }
    return 1;
}

void sim_hal_sync(void) {
    if (flash_mem) msync(flash_mem, SIM_FLASH_SIZE, MS_SYNC);
    if (eeprom_mem) msync(eeprom_mem, EEPROM_SIZE, MS_SYNC);
}

/* ---------------------------------------------------------------- "interrupts"
 * The USB backend threads run the code that is an interrupt handler on the
 * device (HID GET/SET_REPORT). __disable_irq() keeps them out. */

#ifdef PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP
static pthread_mutex_t irq_lock = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
#else
static pthread_mutex_t irq_lock = PTHREAD_RECURSIVE_MUTEX_INITIALIZER;
#endif

void __disable_irq(void) { pthread_mutex_lock(&irq_lock); }
void __enable_irq(void) { pthread_mutex_unlock(&irq_lock); }
void sim_isr_enter(void) { pthread_mutex_lock(&irq_lock); }
void sim_isr_exit(void) { pthread_mutex_unlock(&irq_lock); }

/* ---------------------------------------------------------------- timing */

static uint64_t elapsed_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)(t.tv_sec - boot_time.tv_sec) * 1000000ULL + (t.tv_nsec - boot_time.tv_nsec) / 1000;
}

uint32_t millis(void) { return (uint32_t)(elapsed_us() / 1000); }
uint32_t micros(void) { return (uint32_t)elapsed_us(); }

static void plain_sleep_us(uint64_t us) {
    struct timespec t = {(time_t)(us / 1000000), (long)(us % 1000000) * 1000L};
    while (nanosleep(&t, &t) < 0 && errno == EINTR) {
    }
}

/* make OPT="-O2 -g -DSIM_PRECISE_SLEEP=1" tries the
 * macOS way of sleeping on Linux. */
#if defined(__APPLE__) && !defined(SIM_PRECISE_SLEEP)
#define SIM_PRECISE_SLEEP 1
#endif

void sim_sleep_us(uint64_t us) {
#if SIM_PRECISE_SLEEP
    /* A macOS runner wakes a short sleep milliseconds late, which made the
     * firmware several times slower than on Linux (its start-up took 5-10 s
     * instead of 1.5 s, and replies missed the host's timeouts). Sleep to
     * within SPIN_US of the deadline, then spin. */
    enum { SPIN_US = 2000 };
    uint64_t deadline = elapsed_us() + us;
    if (us > SPIN_US) plain_sleep_us(us - SPIN_US);
    while (elapsed_us() < deadline) sched_yield();
#else
    plain_sleep_us(us);
#endif
}

void sim_precise_timers(void) {
#ifdef __APPLE__
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#endif
}

void delay(uint32_t ms) { sim_sleep_us((uint64_t)ms * 1000); }

void delayMicroseconds(uint32_t us) { sim_sleep_us(us); }

/* Firmware busy loops (waiting for a button, a USB packet...) call yield(),
 * but the sketch defines yield() as empty. The USB receive path sleeps a
 * little when there is nothing to read, see usb_sim.cpp. */

/* ---------------------------------------------------------------- Time library */

static time_t time_base;
static uint32_t time_base_ms;
static bool time_is_set;

time_t now(void) { return time_base + (time_t)((millis() - time_base_ms) / 1000); }
void setTime(time_t t) {
    time_base = t;
    time_base_ms = millis();
    time_is_set = true;
}
timeStatus_t timeStatus(void) { return time_is_set ? timeSet : timeNotSet; }

/* ---------------------------------------------------------------- pins */

static uint16_t noise16(void) {
    uint16_t v;
    if (!sim_random(&v, sizeof v)) v = (uint16_t)rand();
    return v;
}

long random_range(long lo, long hi) {
    if (hi <= lo) return lo;
    uint64_t v;
    if (!sim_random(&v, sizeof v)) v = (uint64_t)rand();
    return lo + (long)(v % (uint64_t)(hi - lo));
}
void randomSeed(unsigned long) {}

void pinMode(uint8_t, uint8_t) {}
void digitalWrite(uint8_t, uint8_t) {}
void digitalWriteFast(uint8_t, uint8_t) {}
void analogReadResolution(unsigned int) {}
void analogReadAveraging(unsigned int) {}
void analogWriteResolution(unsigned int) {}
void analogWrite(uint8_t, int) {}

uint8_t digitalRead(uint8_t pin) {
    (void)pin; /* pin 33 low for 3 s = bootloader request; keep it high */
    return HIGH;
}

int analogRead(uint8_t pin) {
    /* A12 tells the hardware apart: tied to 3.3 V on OnlyKey, floating on DUO. */
    if (pin == A12) return sim_config.duo ? 20000 + (noise16() % 20000) : 64000 + (noise16() % 1000);
    return noise16();
}

/* Untouched pads read a stable baseline with a little noise. Presses are
 * injected directly into touch_sense_loop(), see sim_take_button_press(). */
int touchRead(uint8_t pin) {
    (void)pin;
    return 1000 + (noise16() % 8);
}

/* ---------------------------------------------------------------- LED */

extern "C" void sim_led_show(uint8_t r, uint8_t g, uint8_t b) {
    static int last = -1;
    int c = (r << 16) | (g << 8) | b;
    if (c == last) return;
    last = c;
    sim_led_changed(r, g, b);
}

/* ---------------------------------------------------------------- EEPROM */

static inline bool ee_ok(uintptr_t a) { return a < EEPROM_SIZE; }

uint8_t eeprom_read_byte(const uint8_t *addr) {
    uintptr_t a = (uintptr_t)addr;
    return ee_ok(a) ? eeprom_mem[a] : 0;
}
uint16_t eeprom_read_word(const uint16_t *addr) {
    uintptr_t a = (uintptr_t)addr;
    uint16_t v = 0;
    for (int i = 1; i >= 0; i--) v = (uint16_t)(v << 8) | eeprom_read_byte((const uint8_t *)(a + i));
    return v;
}
uint32_t eeprom_read_dword(const uint32_t *addr) {
    uintptr_t a = (uintptr_t)addr;
    uint32_t v = 0;
    for (int i = 3; i >= 0; i--) v = (v << 8) | eeprom_read_byte((const uint8_t *)(a + i));
    return v;
}
void eeprom_read_block(void *buf, const void *addr, uint32_t len) {
    uintptr_t a = (uintptr_t)addr;
    for (uint32_t i = 0; i < len; i++) ((uint8_t *)buf)[i] = eeprom_read_byte((const uint8_t *)(a + i));
}
void eeprom_write_byte(uint8_t *addr, uint8_t value) {
    uintptr_t a = (uintptr_t)addr;
    if (ee_ok(a)) eeprom_mem[a] = value;
}
void eeprom_write_word(uint16_t *addr, uint16_t value) {
    uintptr_t a = (uintptr_t)addr;
    for (int i = 0; i < 2; i++) eeprom_write_byte((uint8_t *)(a + i), (uint8_t)(value >> (8 * i)));
}
void eeprom_write_dword(uint32_t *addr, uint32_t value) {
    uintptr_t a = (uintptr_t)addr;
    for (int i = 0; i < 4; i++) eeprom_write_byte((uint8_t *)(a + i), (uint8_t)(value >> (8 * i)));
}
void eeprom_write_block(const void *buf, void *addr, uint32_t len) {
    uintptr_t a = (uintptr_t)addr;
    for (uint32_t i = 0; i < len; i++) eeprom_write_byte((uint8_t *)(a + i), ((const uint8_t *)buf)[i]);
}

/* ---------------------------------------------------------------- flash
 * Same rules as Frank Boesing's flashkinetis library on the MK20DX256:
 * 2 KB sectors, program = AND into erased (all ones) words, sector 0 and
 * the flash configuration field are protected unless asked for. */

#define FSTAT_MGSTAT0 0x01
#define FSTAT_FPVIOL 0x10
#define FSTAT_ACCERR 0x20

static long flash_offset(const void *address, unsigned long align) {
    uintptr_t a = (uintptr_t)address;
    a &= ~(uintptr_t)(align - 1);
    if (a < SIM_FLASH_BASE || a >= SIM_FLASH_BASE + SIM_FLASH_SIZE) {
        sim_log("flash: access outside program flash at %p", address);
        return -1;
    }
    return (long)(a - SIM_FLASH_BASE);
}

int flashCheckSectorErased(unsigned long *address) {
    long off = flash_offset(address, FLASH_SECTOR_SIZE);
    if (off < 0) return FSTAT_ACCERR;
    for (long i = 0; i < FLASH_SECTOR_SIZE; i++)
        if (flash_mem[off + i] != 0xFF) return FSTAT_MGSTAT0;
    return 0;
}

int flashEraseSector(unsigned long *address, bool allowFirstSector) {
    long off = flash_offset(address, FLASH_SECTOR_SIZE);
    if (off < 0) return FSTAT_ACCERR;
    if (off < FLASH_SECTOR_SIZE && !allowFirstSector) return -1;
    memset(flash_mem + off, 0xFF, FLASH_SECTOR_SIZE);
    return 0;
}

int flashProgramWord(unsigned long *address, unsigned long *data, bool allowFirstSector, bool overrideSafetyForConfig) {
    long off = flash_offset(address, 4);
    if (off < 0) return FSTAT_ACCERR;
    if (off < FLASH_SECTOR_SIZE && !allowFirstSector) return -1;
    if (off >= 0x500 && off <= 0x50C && !overrideSafetyForConfig) return -2;
    uint32_t v = (uint32_t)*data, cur;
    memcpy(&cur, flash_mem + off, 4);
    cur &= v; /* NOR flash: programming only clears bits */
    memcpy(flash_mem + off, &cur, 4);
    return cur == v ? 0 : FSTAT_MGSTAT0;
}

void flashSetFlexRAM(void) {}

unsigned long flashFirstEmptySector(void) {
    uintptr_t adr = SIM_FLASH_BASE + 3 * FLASH_SECTOR_SIZE;
    while (adr < SIM_FLASH_BASE + SIM_FLASH_SIZE && flashCheckSectorErased((unsigned long *)adr)) adr += FLASH_SECTOR_SIZE;
    return adr;
}

int flashSecurityLockBits(uint8_t newValueForFSEC) {
    /* Programs the FSEC byte; the FTFL_FSEC register only reloads at reset. */
    flash_mem[0x40C] &= newValueForFSEC;
    return flash_mem[0x40C] == newValueForFSEC ? 0 : FSTAT_MGSTAT0;
}

void flashEraseAll() {
    memset(flash_mem, 0xFF, SIM_FLASH_SIZE);
    sim_hal_sync();
    sim_log("flash mass erase: the device is blank and will restart");
    sim_cpu_restart();
}

/* ---------------------------------------------------------------- T3Mac */

uint8_t mac[6];
unsigned long serialNum;
char ID[36];
unsigned long chipNum[4];

void read_mac() { serialNum = 0; }
void print_mac() {}
void print_Serial() {}
void print_ID() {}
void CHIP_ID() {
    for (int i = 0; i < 4; i++) chipNum[i] = sim_uid[i];
    snprintf(ID, sizeof ID, "%08lX %08lX %08lX %08lX", chipNum[0], chipNum[1], chipNum[2], chipNum[3]);
}

/* ---------------------------------------------------------------- avr_functions */

extern "C" char *ultoa(unsigned long val, char *buf, int radix) {
    char tmp[72];
    int i = 0;
    do {
        int d = (int)(val % radix);
        tmp[i++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        val /= radix;
    } while (val);
    for (int j = 0; j < i; j++) buf[j] = tmp[i - 1 - j];
    buf[i] = 0;
    return buf;
}
extern "C" char *ltoa(long val, char *buf, int radix) {
    if (val < 0 && radix == 10) {
        buf[0] = '-';
        ultoa((unsigned long)(-val), buf + 1, radix);
        return buf;
    }
    return ultoa((unsigned long)val, buf, radix);
}
extern "C" char *utoa(unsigned int val, char *buf, int radix) { return ultoa(val, buf, radix); }
extern "C" char *itoa(int val, char *buf, int radix) { return ltoa(val, buf, radix); }
