/*
 * Redmi K20 Pro / Mi 9T Pro (raphael, SM8150-AC) touchscreen:
 * Goodix GT9886 / GT9889 (GTX8 "Normandy"), 7-bit I2C address 0x5d.
 *
 * Hardware (from the raphael FDT + Xiaomi goodix_gtx8 driver):
 *   - TLMM SOUTH 0x03d00000; SDA = GPIO57, SCL = GPIO58 (qup19 I2C; bit-banged)
 *   - reset GPIO54 (active low), IRQ GPIO122 (active low), VDD GPIO98, AVDD GPIO100
 *   - 16-bit big-endian register addresses, 8-bit register data
 *   - data: pre-read 12 bytes at 0x4100: [0] event state (0x80 = touch),
 *     [1] & 0x0f = touch count, point i at 0x4100 + 2 + 8*i:
 *       [0] id, [1..2] le16 x, [3..4] le16 y, [5] w
 *     checksum: (u8 sum of touch_num*8 + 4 bytes) == 0
 *     clear: write one zero byte to 0x4100
 *
 * Boot-args:
 *   raptouch=0        disable driver (default 1)
 *   raptouchdelay=N   startup delay in seconds (default 10; after rmx1931 probe)
 *   raptouchlog=1     log every touch event
 *   raptouchswap=1    force SDA=GPIO58 / SCL=GPIO57
 */
#if defined(ARM64_BOARD_CONFIG_SWEET)
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/errno.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>

extern vm_offset_t ml_io_map(vm_offset_t, vm_size_t);
extern kern_return_t thread_terminate(thread_t);
extern void sweet_hid_touch(int finger, int down, int x, int y);
void raphael_touch_init(void);

#define RAP_SOUTH_PA    0x03d00000u
#define RAP_GPIO_CFG(n) ((uint32_t)(n) * 0x1000u)
#define RAP_GPIO_IO(n)  (RAP_GPIO_CFG(n) + 4u)

#define RAP_PIN_SDA     57u
#define RAP_PIN_SCL     58u
#define RAP_PIN_RESET   54u
#define RAP_PIN_IRQ     122u
#define RAP_PIN_VDD     98u
#define RAP_PIN_AVDD    100u

#define RAP_I2C_ADDR    0x5du
#define RAP_MAX_FINGERS 10u
#define RAP_PANEL_W     1080
#define RAP_PANEL_H     2340

#define GT_REG_COOR     0x4100u
#define GT_PREREAD      12u     /* 2 header + 8 (first point) + 2 */

static struct rap_state {
	vm_offset_t gpio;
	int log, delay_s;
	bool started;
	unsigned sda, scl;
	int x[RAP_MAX_FINGERS], y[RAP_MAX_FINGERS];
	uint32_t active;
} rp;
static int rap_sleep_chan;
static unsigned rap_first_sda = RAP_PIN_SDA, rap_first_scl = RAP_PIN_SCL;

static uint32_t
rap_rd(vm_offset_t base, uint32_t off)
{
	uint32_t v = *(volatile uint32_t *)(base + off);
	__asm__ volatile("dmb oshld" ::: "memory");
	return v;
}

static void
rap_wr(vm_offset_t base, uint32_t off, uint32_t val)
{
	__asm__ volatile("dmb oshst" ::: "memory");
	*(volatile uint32_t *)(base + off) = val;
	__asm__ volatile("dsb osh" ::: "memory");
}

static void
rap_wait(unsigned ms)
{
	uint64_t deadline;
	clock_interval_to_deadline(ms, NSEC_PER_MSEC, &deadline);
	(void)assert_wait_deadline(&rap_sleep_chan, THREAD_UNINT, deadline);
	thread_block(THREAD_CONTINUE_NULL);
}

/* TLMM: [1:0] pull, [5:2] mux, [8:6] drive (mA/2 - 1), [9] output enable. */
static void
rap_gpio(unsigned pin, unsigned mux, unsigned pull, unsigned drive, bool out, bool high)
{
	uint32_t off = RAP_GPIO_CFG(pin);
	if (out) {
		rap_wr(rp.gpio, RAP_GPIO_IO(pin),
		    (rap_rd(rp.gpio, RAP_GPIO_IO(pin)) & ~2u) | (high ? 2u : 0u));
	}
	uint32_t cfg = rap_rd(rp.gpio, off) & ~0x3ffu;
	cfg |= (mux << 2) | pull | (drive << 6) | (out ? 0x200u : 0u);
	rap_wr(rp.gpio, off, cfg);
}

/* ---- open-drain TLMM GPIO I2C (100 kHz-ish) ---- */

static inline void
rap_bb_delay(void)
{
	delay(2);
}

static inline void
rap_sda_hi(void)
{
	rap_wr(rp.gpio, RAP_GPIO_CFG(rp.sda), 0x003u | (2u << 6));
}

static inline void
rap_sda_lo(void)
{
	rap_wr(rp.gpio, RAP_GPIO_CFG(rp.sda), 0x203u | (2u << 6));
}

static inline bool
rap_sda_in(void)
{
	return (rap_rd(rp.gpio, RAP_GPIO_IO(rp.sda)) & 1u) != 0;
}

static inline void
rap_scl_lo(void)
{
	rap_wr(rp.gpio, RAP_GPIO_CFG(rp.scl), 0x203u | (2u << 6));
}

static bool
rap_scl_hi(void)
{
	rap_wr(rp.gpio, RAP_GPIO_CFG(rp.scl), 0x003u | (2u << 6));
	for (unsigned i = 0; i < 4000u; ++i) {
		if (rap_rd(rp.gpio, RAP_GPIO_IO(rp.scl)) & 1u) {
			return true;
		}
		delay(1);
	}
	return false;
}

static void
rap_bb_stop(void)
{
	rap_sda_lo();
	rap_bb_delay();
	(void)rap_scl_hi();
	rap_bb_delay();
	rap_sda_hi();
	rap_bb_delay();
}

static bool
rap_bb_start(void)
{
	rap_sda_hi();
	rap_bb_delay();
	if (!rap_scl_hi()) {
		return false;
	}
	rap_bb_delay();
	rap_sda_lo();
	rap_bb_delay();
	rap_scl_lo();
	rap_bb_delay();
	return true;
}

static void
rap_bb_init(void)
{
	rap_wr(rp.gpio, RAP_GPIO_IO(rp.sda),
	    rap_rd(rp.gpio, RAP_GPIO_IO(rp.sda)) & ~2u);
	rap_wr(rp.gpio, RAP_GPIO_IO(rp.scl),
	    rap_rd(rp.gpio, RAP_GPIO_IO(rp.scl)) & ~2u);
	rap_sda_hi();
	(void)rap_scl_hi();
	delay(5);
	if (!rap_sda_in()) {
		for (unsigned i = 0; i < 9u && !rap_sda_in(); ++i) {
			rap_scl_lo();
			delay(5);
			(void)rap_scl_hi();
			delay(5);
		}
		rap_bb_stop();
	}
}

static bool
rap_bb_tx_byte(uint8_t b, bool *got_ack)
{
	*got_ack = false;
	for (int bit = 7; bit >= 0; --bit) {
		if ((b >> (unsigned)bit) & 1u) {
			rap_sda_hi();
		} else {
			rap_sda_lo();
		}
		rap_bb_delay();
		if (!rap_scl_hi()) {
			return false;
		}
		rap_bb_delay();
		rap_scl_lo();
	}
	rap_sda_hi();
	rap_bb_delay();
	if (!rap_scl_hi()) {
		return false;
	}
	*got_ack = !rap_sda_in();
	rap_bb_delay();
	rap_scl_lo();
	return true;
}

static bool
rap_bb_rx_byte(uint8_t *out, bool send_ack)
{
	uint8_t val = 0;
	rap_sda_hi();
	for (int bit = 7; bit >= 0; --bit) {
		rap_bb_delay();
		if (!rap_scl_hi()) {
			return false;
		}
		if (rap_sda_in()) {
			val |= (uint8_t)(1u << (unsigned)bit);
		}
		rap_bb_delay();
		rap_scl_lo();
	}
	if (send_ack) {
		rap_sda_lo();
	} else {
		rap_sda_hi();
	}
	rap_bb_delay();
	if (!rap_scl_hi()) {
		return false;
	}
	rap_bb_delay();
	rap_scl_lo();
	rap_sda_hi();
	*out = val;
	return true;
}

/* 16-bit register address (hi byte first), then read. */
static int
rap_read16(uint16_t reg, uint8_t *buf, unsigned len)
{
	bool ack = false;
	if (!len) {
		return 0;
	}
	if (!rap_bb_start()) {
		rap_bb_stop();
		return EBUSY;
	}
	if (!rap_bb_tx_byte((uint8_t)(RAP_I2C_ADDR << 1), &ack) || !ack ||
	    !rap_bb_tx_byte((uint8_t)(reg >> 8), &ack) || !ack ||
	    !rap_bb_tx_byte((uint8_t)(reg & 0xffu), &ack) || !ack) {
		rap_bb_stop();
		return ack ? ETIMEDOUT : ENXIO;
	}
	if (!rap_bb_start() ||
	    !rap_bb_tx_byte((uint8_t)((RAP_I2C_ADDR << 1) | 1u), &ack) || !ack) {
		rap_bb_stop();
		return ack ? ETIMEDOUT : ENXIO;
	}
	for (unsigned i = 0; i < len; ++i) {
		if (!rap_bb_rx_byte(&buf[i], (i + 1u) < len)) {
			rap_bb_stop();
			return ETIMEDOUT;
		}
	}
	rap_bb_stop();
	return 0;
}

static int
rap_write16(uint16_t reg, const uint8_t *buf, unsigned len)
{
	bool ack = false;
	if (!rap_bb_start()) {
		rap_bb_stop();
		return EBUSY;
	}
	if (!rap_bb_tx_byte((uint8_t)(RAP_I2C_ADDR << 1), &ack) || !ack ||
	    !rap_bb_tx_byte((uint8_t)(reg >> 8), &ack) || !ack ||
	    !rap_bb_tx_byte((uint8_t)(reg & 0xffu), &ack) || !ack) {
		rap_bb_stop();
		return ack ? ETIMEDOUT : ENXIO;
	}
	for (unsigned i = 0; i < len; ++i) {
		if (!rap_bb_tx_byte(buf[i], &ack) || !ack) {
			rap_bb_stop();
			return ack ? ETIMEDOUT : ENXIO;
		}
	}
	rap_bb_stop();
	return 0;
}

static void
rap_power_on(void)
{
	/* Rail enables: VDD = GPIO98, AVDD = GPIO100 (active high). */
	rap_gpio(RAP_PIN_VDD, 0, 0, 3, true, true);
	rap_gpio(RAP_PIN_AVDD, 0, 0, 3, true, true);
	rap_gpio(RAP_PIN_IRQ, 0, 3, 3, false, false);
	rap_wait(10);
	rap_gpio(RAP_PIN_RESET, 0, 0, 3, true, false);
	rap_wait(20);
	rap_gpio(RAP_PIN_RESET, 0, 0, 3, true, true);
	rap_wait(60);
}

static bool
rap_reset_and_probe(void)
{
	for (unsigned attempt = 1; attempt <= 3; ++attempt) {
		uint8_t st = 0;
		rap_gpio(RAP_PIN_RESET, 0, 0, 3, true, false);
		rap_wait(2);
		rap_gpio(RAP_PIN_RESET, 0, 0, 3, true, true);
		rap_wait(5);
		int err = rap_read16(GT_REG_COOR, &st, 1);
		printf("RAPHAEL TOUCH: probe sda=%u scl=%u attempt %u err=%d status=%#x\n",
		    rp.sda, rp.scl, attempt, err, st);
		if (err == 0) {
			rap_wait(95);
			return true;
		}
		rap_wait(30);
	}
	return false;
}

static void
rap_release_all(void)
{
	for (unsigned id = 0; id < RAP_MAX_FINGERS; ++id) {
		if (rp.active & (1u << id)) {
			sweet_hid_touch((int)id, 0, rp.x[id], rp.y[id]);
		}
	}
	rp.active = 0;
}

static void
rap_clear_event(void)
{
	uint8_t zero = 0;
	(void)rap_write16(GT_REG_COOR, &zero, 1);
}

static int
rap_poll_once(unsigned *logged)
{
	uint8_t buf[GT_PREREAD + RAP_MAX_FINGERS * 8u];
	int err = rap_read16(GT_REG_COOR, buf, GT_PREREAD);
	if (err) {
		return err;
	}
	if ((buf[0] & 0x80u) == 0) {
		return 0;       /* no touch event pending */
	}
	unsigned n = buf[1] & 0x0fu;
	if (n > RAP_MAX_FINGERS) {
		rap_clear_event();
		return EINVAL;
	}
	if (n > 1u) {
		err = rap_read16((uint16_t)(GT_REG_COOR + GT_PREREAD), &buf[GT_PREREAD],
		    (n - 1u) * 8u);
		if (err) {
			return err;
		}
	}
	uint8_t sum = 0;
	for (unsigned i = 0; i < n * 8u + 4u; ++i) {
		sum = (uint8_t)(sum + buf[i]);
	}
	if (sum != 0) {
		rap_clear_event();
		return EINVAL;
	}

	uint32_t new_active = 0;
	for (unsigned i = 0; i < n; ++i) {
		const uint8_t *p = &buf[2 + i * 8u];
		unsigned id = p[0];
		int x = (int)((unsigned)p[1] | ((unsigned)p[2] << 8));
		int y = (int)((unsigned)p[3] | ((unsigned)p[4] << 8));
		if (id >= RAP_MAX_FINGERS) {
			continue;
		}
		if (x < 0 || x >= RAP_PANEL_W || y < 0 || y >= RAP_PANEL_H) {
			continue;
		}
		new_active |= (1u << id);
		bool was = (rp.active & (1u << id)) != 0;
		if (rp.log || (!was && *logged < 40u)) {
			if (!was) {
				(*logged)++;
			}
			printf("RAPHAEL TOUCH: slot=%u %s x=%d y=%d w=%u\n",
			    id, was ? "move" : "down", x, y, p[5]);
		}
		rp.x[id] = x;
		rp.y[id] = y;
		sweet_hid_touch((int)id, 1, x, y);
	}
	for (unsigned id = 0; id < RAP_MAX_FINGERS; ++id) {
		if ((rp.active & (1u << id)) && !(new_active & (1u << id))) {
			if (rp.log || *logged < 40u) {
				(*logged)++;
				printf("RAPHAEL TOUCH: slot=%u up x=%d y=%d\n", id, rp.x[id], rp.y[id]);
			}
			sweet_hid_touch((int)id, 0, rp.x[id], rp.y[id]);
		}
	}
	rp.active = new_active;
	rap_clear_event();
	return 0;
}

static void
rap_thread(void *arg, wait_result_t result)
{
	(void)arg;
	(void)result;
	printf("RAPHAEL TOUCH: starting in %d s\n", rp.delay_s);
	rap_wait((unsigned)rp.delay_s * 1000u);

	rp.gpio = ml_io_map(RAP_SOUTH_PA, 0x81000);
	if (!rp.gpio) {
		printf("RAPHAEL TOUCH: MMIO mapping failed\n");
		goto out;
	}
	printf("RAPHAEL TOUCH: TLMM pre sda=%#x/%#x scl=%#x/%#x reset=%#x/%#x vdd=%#x/%#x avdd=%#x/%#x irq=%#x/%#x\n",
	    rap_rd(rp.gpio, RAP_GPIO_CFG(RAP_PIN_SDA)), rap_rd(rp.gpio, RAP_GPIO_IO(RAP_PIN_SDA)),
	    rap_rd(rp.gpio, RAP_GPIO_CFG(RAP_PIN_SCL)), rap_rd(rp.gpio, RAP_GPIO_IO(RAP_PIN_SCL)),
	    rap_rd(rp.gpio, RAP_GPIO_CFG(RAP_PIN_RESET)), rap_rd(rp.gpio, RAP_GPIO_IO(RAP_PIN_RESET)),
	    rap_rd(rp.gpio, RAP_GPIO_CFG(RAP_PIN_VDD)), rap_rd(rp.gpio, RAP_GPIO_IO(RAP_PIN_VDD)),
	    rap_rd(rp.gpio, RAP_GPIO_CFG(RAP_PIN_AVDD)), rap_rd(rp.gpio, RAP_GPIO_IO(RAP_PIN_AVDD)),
	    rap_rd(rp.gpio, RAP_GPIO_CFG(RAP_PIN_IRQ)), rap_rd(rp.gpio, RAP_GPIO_IO(RAP_PIN_IRQ)));

	rap_power_on();

	bool found = false;
	for (unsigned cfg = 0; cfg < 2 && !found; ++cfg) {
		if (cfg == 0) {
			rp.sda = rap_first_sda;
			rp.scl = rap_first_scl;
		} else {
			rp.sda = rap_first_scl;
			rp.scl = rap_first_sda;
		}
		rap_bb_init();
		printf("RAPHAEL TOUCH: bus sda=%u scl=%u idle sda=%u scl=%u\n",
		    rp.sda, rp.scl, rap_sda_in() ? 1u : 0u,
		    (rap_rd(rp.gpio, RAP_GPIO_IO(rp.scl)) & 1u) ? 1u : 0u);
		found = rap_reset_and_probe();
	}
	if (!found) {
		printf("RAPHAEL TOUCH: no Goodix at 0x5d; giving up\n");
		goto out;
	}
	printf("RAPHAEL TOUCH: Goodix GT9888/GT9886 detected at 0x5d (sda=%u scl=%u)\n",
	    rp.sda, rp.scl);

	unsigned logged = 0, ticks = 0;
	uint64_t total_errors = 0, total_events = 0;
	unsigned errors = 0;
	while (1) {
		bool irq_low = (rap_rd(rp.gpio, RAP_GPIO_IO(RAP_PIN_IRQ)) & 1u) == 0;
		ticks++;
		bool periodic = (ticks % 5u) == 0u;
		if (irq_low || periodic) {
			int err = rap_poll_once(&logged);
			if (err) {
				total_errors++;
				if ((errors++ % 100u) == 0u) {
					printf("RAPHAEL TOUCH: poll err=%d (total %llu)\n",
					    err, (unsigned long long)total_errors);
				}
				if (errors == 10u) {
					rap_release_all();
				}
				rap_wait(irq_low ? 4 : 10);
			} else {
				errors = 0;
				total_events++;
				if (total_events == 1u) {
					printf("RAPHAEL TOUCH: first event read OK\n");
				}
				rap_wait(irq_low ? 4 : 10);
			}
		} else {
			rap_wait(4);
		}
		if ((ticks % 2000u) == 0u) {
			uint8_t st = 0;
			(void)rap_read16(GT_REG_COOR, &st, 1);
			printf("RAPHAEL TOUCH: hb ticks=%u irq_low=%d active=%#x events=%llu errors=%llu sta=%#x\n",
			    ticks, irq_low ? 1 : 0, rp.active,
			    (unsigned long long)total_events, (unsigned long long)total_errors, st);
		}
	}
out:
	printf("RAPHAEL TOUCH: thread exits\n");
	(void)thread_terminate(current_thread());
	thread_block(THREAD_CONTINUE_NULL);
}

void
raphael_touch_init(void)
{
	int enabled = 1;
	int swap = 0;
	thread_t thread;
	if (rp.started) {
		return;
	}
	rp.started = true;
	rp.delay_s = 10;
	(void)PE_parse_boot_argn("raptouch", &enabled, sizeof(enabled));
	(void)PE_parse_boot_argn("raptouchlog", &rp.log, sizeof(rp.log));
	(void)PE_parse_boot_argn("raptouchdelay", &rp.delay_s, sizeof(rp.delay_s));
	(void)PE_parse_boot_argn("raptouchswap", &swap, sizeof(swap));
	if (!enabled) {
		printf("RAPHAEL TOUCH: disabled (raptouch=0)\n");
		return;
	}
	if (swap) {
		rap_first_sda = RAP_PIN_SCL;
		rap_first_scl = RAP_PIN_SDA;
	}
	kern_return_t kr = kernel_thread_start(rap_thread, NULL, &thread);
	if (kr == KERN_SUCCESS) {
		thread_deallocate(thread);
	} else {
		printf("RAPHAEL TOUCH: kernel_thread_start failed %d\n", kr);
	}
}
#endif /* ARM64_BOARD_CONFIG_SWEET */
