// SPDX-License-Identifier: GPL-2.0-only
/*
 * QuickLogic EOS S3 sensor hub running the Kyocera "micon" firmware
 * (BALMUDA Phone X01A). DRAFT, untested on hardware.
 *
 * Protocol reverse-engineered from the Kyocera 4.19 vendor kernel:
 *   drivers/input/misc/micon/ql/{qlspi.c,qlspi_linux.c,qlmcu.c,qleos_s3.c,qlpower.c}
 *   drivers/input/misc/sensors/sensor_micon_eoss3.c
 *
 * The hub has no flash: M4 and FFE images are loaded into SRAM on every
 * power-up. Only raw accel/gyro/magn/pressure polling is implemented; the
 * firmware batching, fusion and event features are left alone.
 */

#include <linux/bits.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/gpio/consumer.h>
#include <linux/interrupt.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/pinctrl/consumer.h>
#include <linux/regulator/consumer.h>
#include <linux/slab.h>
#include <linux/spi/spi.h>
#include <linux/unaligned.h>

#include <linux/iio/iio.h>

/* SPI "TLC" bridge registers (qlspi_tlc.h) */
#define TLC_OP_WRITE		BIT(7)
#define TLC_MEM_ADDR0		0x20	/* addr[4], 4 pad bytes, then MEM_DATA at 0x28 */
#define TLC_AHB_STATUS		0x2f
#define TLC_AHB_ACCESS_CTL	0x30
#define TLC_DMA_ADDR0		0x38	/* addr[4], burst size[2] at 0x3c */
#define TLC_DMA_STATUS		0x3f
#define TLC_DMA_RD_DATA		0x40
#define TLC_DEVICE_ID		0x7f
#define TLC_DEVICE_ID_EOSS3	0x21
#define TLC_READ_DUMMY		2	/* cmd byte + 2 dummy bytes before data */
#define TLC_MAX_WAIT		50

/* EOS S3 memory map (qlspi_tlc.h, qlmemorymap.h, qlmcu.c) */
#define S3_M4_SRAM		0x20000000
#define S3_CMD_ADDR		0x2007f000
#define S3_RESULT_ADDR		0x2007f044
#define S3_SNS_DATA_ADDR	0x2007f100
#define S3_CRC_M4_ADDR		0x2007f200
#define S3_CRC_FFE_ADDR		0x2007f280
#define S3_CLK_CTRL_C_0		0x40004010
#define S3_C01_CLK_GATE		0x40004040
#define S3_C08_X4_CLK_GATE	0x40004048
#define S3_C08_X1_CLK_GATE	0x4000404c
#define S3_FFE_SW_RESET		0x40004084
#define S3_CLK_SWITCH_FOR_C	0x40004134
#define S3_MISC_POR_0		0x40004400
#define S3_FFE_STATUS		0x40004490
#define S3_FFE_PWR_MODE_CFG	0x40004494
#define S3_FFE_PD_SRC_MASK_N	0x40004498
#define S3_FFE_WU_SRC_MASK_N	0x4000449c
#define S3_FFE_FB_PF_SW_WU	0x40004610
#define S3_AIP_OSC_STA_0	0x400054a0
#define S3_FFE_DM0		0x40040000
#define S3_FFE_SM0		0x40044000
#define S3_FFE_CM		0x40050000

/* Result word (qleos_s3.h) */
#define INTREQ_HOST_CMD		BIT_ULL(0)
#define INTREQ_BOOT_DONE	BIT_ULL(1)
#define INTREQ_WDT_EXPIRED	BIT_ULL(59)
#define INTREQ_HOST_CMD_ERR	GENMASK_ULL(62, 60)
#define INTREQ_ERROR		BIT_ULL(63)

/* Host command code = purpose << 16 | type << 8 | cmd */
#define HC(p, t, c)		(((p) << 16) | ((t) << 8) | (c))
#define HC_SPI_SCALE		HC(0x00, 0x09, 0x00)
#define HC_CRC_CHECK		HC(0x00, 0x03, 0x00)
#define HC_SNS_INIT(s)		HC(0x01, (s), 0x00)
#define HC_SNS_RANGE(s)		HC(0x01, (s), 0x01)
#define HC_SNS_ODR(s)		HC(0x01, (s), 0x02)
#define HC_SNS_MEAS_MODE(s)	HC(0x01, (s), 0x03)
#define HC_STC_ENABLE_TASK	HC(0x03, 0x00, 0x00)
#define HC_STC_TASK_PERIOD	HC(0x03, 0x00, 0x02)
#define HC_STC_ENABLE_PROC	HC(0x03, 0x01, 0x00)
#define HC_STC_PROC_PERIOD	HC(0x03, 0x01, 0x01)
#define HC_ASC_ENABLE_M4_FUS	HC(0x04, 0x00, 0x00)
#define HC_ASC_M4_FUS_PERIOD	HC(0x04, 0x00, 0x02)
#define HC_ASC_ENABLE_FFE_FUS	HC(0x04, 0x00, 0x03)
#define HC_ASC_FFE_FUS_PERIOD	HC(0x04, 0x00, 0x05)
#define HC_ASC_ENABLE_CALC	HC(0x04, 0x01, 0x00)
#define HC_ASC_CALC_PERIOD	HC(0x04, 0x01, 0x01)
#define HC_FTC_ENABLE_TIMER	HC(0x06, 0x00, 0x00)
#define HC_FTC_TIMER_PERIOD	HC(0x06, 0x00, 0x01)
#define HC_FAT_ENABLE		HC(0x07, 0x00, 0x00)
#define HC_FAT_PERIOD		HC(0x07, 0x00, 0x02)
#define HC_M4AT_ENABLE		HC(0x09, 0x00, 0x00)
#define HC_M4AT_PERIOD		HC(0x09, 0x00, 0x01)

#define HC_PARAM_MAX		32
#define HC_RESP_MAX		56
#define HC_TIMEOUT_MS		4000
#define BOOT_TIMEOUT_MS		3000
#define BOOT_RETRIES		3

#define SPI_SCALE_ENABLED	1
#define ACC_RANGE_4G		2
#define GYRO_RANGE_2000DPS	3
#define MEAS_MODE_LP		0

enum eoss3_sensor {
	SNS_ACCEL,
	SNS_MAGN,
	SNS_GYRO,
	SNS_BARO,
	SNS_MAX,
};

/* Polling periods in ms, indexed by enum eoss3_sensor */
static const u32 eoss3_period_ms[SNS_MAX] = { 10, 100, 10, 480 };

/* Layout of the 0x2007f100 data block (read_all_sensor_value()) */
#define SNS_OFF_ACCEL		0
#define SNS_OFF_MAGN		8
#define SNS_OFF_GYRO		16
#define SNS_OFF_PRESS		24
#define SNS_BLOCK_LEN		0x90
#define SNS_MARK0_OFF		0x1f
#define SNS_MARK0		0xa5
#define SNS_MARK1_OFF		0x8f
#define SNS_MARK1		0x5a

#define XFER_CHUNK		4096
#define XFER_BUF_LEN		(XFER_CHUNK + 16)

#define FW_M4_NAME		"qcom/sm7250/balmuda/x01a/Shub.bin"
#define FW_FFE_NAME		"qcom/sm7250/balmuda/x01a/FFE.bin"

struct eoss3 {
	struct spi_device *spi;
	struct device *dev;

	struct regulator *vmicon18;
	struct regulator *vmicon11;
	struct regulator *vsensor18;
	struct gpio_desc *reset;	/* gpio109, active low */
	struct gpio_desc *host_intr;	/* gpio107, AP -> S3 */
	struct gpio_desc *dev_intr;	/* gpio108, S3 -> AP */
	int irq;

	struct pinctrl *pinctrl;
	struct pinctrl_state *pins_off;
	struct pinctrl_state *pins_cs_low;
	struct pinctrl_state *pins_cs_high;
	struct pinctrl_state *pins_active;

	u32 speed_low;
	u32 speed_high;
	u32 speed_hz;
	bool powered;
	bool discharged;

	/* bus_lock protects tx/rx and every AHB transaction */
	struct mutex bus_lock;
	u8 *tx;
	u8 *rx;

	/* hc_lock serialises host commands */
	struct mutex hc_lock;
	struct completion hc_done;
	struct completion boot_done;
	bool hc_pending;
	unsigned int hc_resp_len;
	u64 hc_result;
	u8 hc_resp[HC_RESP_MAX];

	struct mutex data_lock;
	unsigned long present;	/* BIT(enum eoss3_sensor) */
	struct iio_mount_matrix orientation;
};

/* ---------------------------------------------------------------- TLC */

static int tlc_write(struct eoss3 *st, u8 reg, size_t len)
{
	struct spi_transfer xfer = {
		.tx_buf = st->tx,
		.len = len + 1,
		.speed_hz = st->speed_hz,
		.bits_per_word = 8,
	};

	/* payload is already at st->tx[1..len] */
	st->tx[0] = TLC_OP_WRITE | (reg & 0x7f);
	return spi_sync_transfer(st->spi, &xfer, 1);
}

static int tlc_write_buf(struct eoss3 *st, u8 reg, const void *buf, size_t len)
{
	memcpy(st->tx + 1, buf, len);
	return tlc_write(st, reg, len);
}

static int tlc_read(struct eoss3 *st, u8 reg, size_t len)
{
	struct spi_transfer xfer = {
		.tx_buf = st->tx,
		.rx_buf = st->rx,
		.len = len + 1 + TLC_READ_DUMMY,
		.speed_hz = st->speed_hz,
		.bits_per_word = 8,
	};

	/* result is at st->rx[3..] */
	memset(st->tx, 0, xfer.len);
	st->tx[0] = reg & 0x7f;
	return spi_sync_transfer(st->spi, &xfer, 1);
}

static int tlc_read_u8(struct eoss3 *st, u8 reg, u8 *val)
{
	int ret = tlc_read(st, reg, 1);

	if (!ret)
		*val = st->rx[1 + TLC_READ_DUMMY];
	return ret;
}

static int tlc_wait(struct eoss3 *st, u8 reg, u8 mask, u8 want)
{
	unsigned int i;
	u8 val;
	int ret;

	for (i = 0; i < TLC_MAX_WAIT; i++) {
		ret = tlc_read_u8(st, reg, &val);
		if (ret)
			return ret;
		if ((val & mask) == want)
			return 0;
	}
	return -ETIMEDOUT;
}

static int tlc_set_ahb_access(struct eoss3 *st)
{
	u8 v = 0x03;
	int ret;

	mutex_lock(&st->bus_lock);
	ret = tlc_write_buf(st, TLC_AHB_ACCESS_CTL, &v, 1);
	mutex_unlock(&st->bus_lock);
	return ret;
}

/* shub_ahb_write(): addr | 3, four pad bytes, data, pad to 4 and one extra byte */
static int ahb_write_chunk(struct eoss3 *st, u32 addr, const u8 *data, size_t len)
{
	size_t padded = ALIGN(len, 4) + 1;
	u8 *p = st->tx + 1;
	int ret;

	ret = tlc_wait(st, TLC_AHB_STATUS, BIT(0), 0);
	if (ret)
		return ret;

	memset(p, 0, 8 + padded);
	put_unaligned_le32(addr | 0x3, p);
	memcpy(p + 8, data, len);
	return tlc_write(st, TLC_MEM_ADDR0, 8 + padded);
}

/* shub_ahb_read_dma() with OPT_AHB_READ + OPT_READ_BURST_SIZE + QLSPI_PADDING_EN */
static int ahb_read_chunk(struct eoss3 *st, u32 addr, u8 *data, size_t len)
{
	size_t padded = ALIGN(len, 4);
	int ret;

	put_unaligned_le32(addr, st->tx + 1);
	put_unaligned_le16(padded - 4, st->tx + 5);
	ret = tlc_write(st, TLC_DMA_ADDR0, 6);
	if (ret)
		return ret;

	ret = tlc_wait(st, TLC_DMA_STATUS, BIT(0), 0);
	if (ret)
		return ret;

	ret = tlc_read(st, TLC_DMA_RD_DATA, padded);
	if (ret)
		return ret;

	memcpy(data, st->rx + 1 + TLC_READ_DUMMY, len);
	return 0;
}

static size_t ahb_chunk_len(u32 addr, size_t len)
{
	u32 boundary = (addr + 0x10000) & 0xffff0000;

	return min3(len, (size_t)XFER_CHUNK, (size_t)(boundary - addr));
}

static int ahb_write(struct eoss3 *st, u32 addr, const void *buf, size_t len)
{
	const u8 *p = buf;
	int ret = 0;

	if (addr & 3)
		return -EINVAL;

	mutex_lock(&st->bus_lock);
	while (len) {
		size_t n = ahb_chunk_len(addr, len);

		ret = ahb_write_chunk(st, addr, p, n);
		if (ret)
			break;
		addr += n;
		p += n;
		len -= n;
	}
	mutex_unlock(&st->bus_lock);
	return ret;
}

static int ahb_read(struct eoss3 *st, u32 addr, void *buf, size_t len)
{
	u8 *p = buf;
	int ret = 0;

	if (addr & 3)
		return -EINVAL;

	mutex_lock(&st->bus_lock);
	while (len) {
		size_t n = ahb_chunk_len(addr, len);

		ret = ahb_read_chunk(st, addr, p, n);
		if (ret)
			break;
		addr += n;
		p += n;
		len -= n;
	}
	mutex_unlock(&st->bus_lock);
	return ret;
}

static int ahb_write32(struct eoss3 *st, u32 addr, u32 val)
{
	__le32 v = cpu_to_le32(val);

	return ahb_write(st, addr, &v, sizeof(v));
}

static int ahb_read32(struct eoss3 *st, u32 addr, u32 *val)
{
	__le32 v;
	int ret = ahb_read(st, addr, &v, sizeof(v));

	if (!ret)
		*val = le32_to_cpu(v);
	return ret;
}

/* -------------------------------------------------- interrupts and HC */

/* send_erase_interrupt_factor_command() */
static int eoss3_ack(struct eoss3 *st, u64 ack)
{
	unsigned long timeout;
	u8 buf[12] = { };
	int ret;

	if (!ack)
		return 0;

	put_unaligned_le64(ack, buf + 4);
	ret = ahb_write(st, S3_CMD_ADDR, buf, sizeof(buf));
	if (ret)
		return ret;

	gpiod_set_value_cansleep(st->host_intr, 1);
	udelay(10);
	gpiod_set_value_cansleep(st->host_intr, 0);

	/* qlspi_check_for_gpio_if_low() */
	timeout = jiffies + msecs_to_jiffies(1000);
	while (gpiod_get_value_cansleep(st->dev_intr)) {
		if (time_after(jiffies, timeout))
			return -ETIMEDOUT;
		usleep_range(20, 50);
	}
	return 0;
}

/* qleos_s3_isr() reduced to what the polling driver needs */
static irqreturn_t eoss3_irq_thread(int irq, void *data)
{
	struct eoss3 *st = data;
	u8 buf[8 + HC_RESP_MAX];
	unsigned int len, retry;
	bool hc_pending;
	u64 result;
	int ret;

	for (retry = 0; ; retry++) {
		hc_pending = READ_ONCE(st->hc_pending);
		len = 8 + READ_ONCE(st->hc_resp_len);

		ret = ahb_read(st, S3_RESULT_ADDR, buf, len);
		if (ret) {
			dev_err_ratelimited(st->dev, "result read failed: %d\n", ret);
			return IRQ_HANDLED;
		}
		result = get_unaligned_le64(buf);

		/* STATUS_AP2S3HIGH_AND_NOHOSTCMDIRQ: stock retries the read */
		if (!hc_pending || (result & INTREQ_HOST_CMD) || retry >= 10)
			break;
		usleep_range(1000, 2000);
	}

	dev_dbg(st->dev, "irq result %016llx\n", result);

	if (hc_pending && (result & INTREQ_HOST_CMD)) {
		gpiod_set_value_cansleep(st->host_intr, 0);
		st->hc_result = result;
		memcpy(st->hc_resp, buf + 8, len - 8);
		ret = eoss3_ack(st, INTREQ_HOST_CMD);
		if (ret)
			dev_err(st->dev, "HC ack failed: %d\n", ret);
		complete(&st->hc_done);
	} else {
		ret = eoss3_ack(st, result);
		if (ret)
			dev_err(st->dev, "ack %016llx failed: %d\n", result, ret);
	}

	if (result & INTREQ_BOOT_DONE)
		complete(&st->boot_done);
	if (result & INTREQ_WDT_EXPIRED)
		dev_err(st->dev, "hub watchdog expired, reload needed\n");
	if (result & INTREQ_ERROR)
		dev_err(st->dev, "hub reported INTREQ_ERROR\n");

	return IRQ_HANDLED;
}

static void eoss3_set_speed(struct eoss3 *st, u32 hz)
{
	mutex_lock(&st->bus_lock);
	st->speed_hz = hz;
	mutex_unlock(&st->bus_lock);
}

/* qleoss3_hostcmd() */
static int eoss3_hc(struct eoss3 *st, u32 code, const void *param,
		    unsigned int plen, void *resp, unsigned int rlen)
{
	u8 buf[4 + HC_PARAM_MAX];
	int ret;

	if (plen > HC_PARAM_MAX || rlen > HC_RESP_MAX)
		return -EINVAL;

	mutex_lock(&st->hc_lock);

	put_unaligned_le32(code, buf);
	if (plen)
		memcpy(buf + 4, param, plen);

	if (code == HC_SPI_SCALE)
		eoss3_set_speed(st, st->speed_low);

	reinit_completion(&st->hc_done);
	st->hc_result = 0;
	WRITE_ONCE(st->hc_resp_len, rlen);

	ret = ahb_write(st, S3_CMD_ADDR, buf, 4 + plen);
	if (ret)
		goto out;

	WRITE_ONCE(st->hc_pending, true);
	gpiod_set_value_cansleep(st->host_intr, 1);

	if (!wait_for_completion_timeout(&st->hc_done,
					 msecs_to_jiffies(HC_TIMEOUT_MS))) {
		gpiod_set_value_cansleep(st->host_intr, 0);
		dev_err(st->dev, "HC %08x timed out\n", code);
		ret = -ETIMEDOUT;
		goto out;
	}

	if (st->hc_result & INTREQ_HOST_CMD_ERR) {
		dev_dbg(st->dev, "HC %08x error, result %016llx\n",
			code, st->hc_result);
		ret = -EREMOTEIO;
	}

	if (rlen && resp)
		memcpy(resp, st->hc_resp, rlen);

	if (!ret && code == HC_SPI_SCALE && plen && buf[4] == SPI_SCALE_ENABLED)
		eoss3_set_speed(st, st->speed_high);
out:
	WRITE_ONCE(st->hc_pending, false);
	WRITE_ONCE(st->hc_resp_len, 0);
	mutex_unlock(&st->hc_lock);
	return ret;
}

static int eoss3_hc_val(struct eoss3 *st, u32 code, u32 val, unsigned int plen)
{
	__le32 v = cpu_to_le32(val);

	return eoss3_hc(st, code, &v, plen, NULL, 0);
}

/* ------------------------------------------------------- power, reset */

static int eoss3_pins(struct eoss3 *st, struct pinctrl_state *s)
{
	int ret = pinctrl_select_state(st->pinctrl, s);

	if (ret)
		dev_err(st->dev, "pinctrl select failed: %d\n", ret);
	return ret;
}

/* qlpower_enable(0) */
static void eoss3_power_off(struct eoss3 *st)
{
	if (!st->powered)
		return;

	gpiod_set_value_cansleep(st->reset, 1);
	udelay(20);
	eoss3_pins(st, st->pins_cs_low);
	usleep_range(1000, 1100);
	regulator_disable(st->vsensor18);
	usleep_range(2000, 2100);
	regulator_disable(st->vmicon11);
	usleep_range(15000, 15100);
	regulator_disable(st->vmicon18);
	eoss3_pins(st, st->pins_off);
	st->powered = false;
}

static int eoss3_rails_on(struct eoss3 *st)
{
	int ret;

	ret = regulator_enable(st->vmicon18);
	if (ret)
		return ret;
	usleep_range(15000, 15100);

	ret = regulator_enable(st->vmicon11);
	if (ret)
		goto err_18;
	usleep_range(15000, 15100);

	ret = regulator_enable(st->vsensor18);
	if (ret)
		goto err_11;
	usleep_range(1000, 1100);
	return 0;

err_11:
	regulator_disable(st->vmicon11);
err_18:
	regulator_disable(st->vmicon18);
	return ret;
}

/* qlpower_enable(1), including the one-time discharge cycle */
static int eoss3_power_on(struct eoss3 *st)
{
	int ret;

	if (st->powered)
		return 0;

	gpiod_set_value_cansleep(st->reset, 1);

	if (!st->discharged) {
		ret = eoss3_rails_on(st);
		if (ret)
			return ret;
		usleep_range(4000, 4100);
		regulator_disable(st->vsensor18);
		usleep_range(2000, 2100);
		regulator_disable(st->vmicon11);
		usleep_range(15000, 15100);
		regulator_disable(st->vmicon18);
		usleep_range(10000, 10100);
		st->discharged = true;
	}

	ret = eoss3_rails_on(st);
	if (ret)
		return ret;
	st->powered = true;

	/* sleep clock (pm8150 gpio3 func1) is part of every non-off state */
	ret = eoss3_pins(st, st->pins_cs_high);
	if (ret)
		goto err;
	usleep_range(1000, 1100);
	ret = eoss3_pins(st, st->pins_active);
	if (ret)
		goto err;
	usleep_range(1000, 1100);
	gpiod_set_value_cansleep(st->reset, 0);
	return 0;

err:
	eoss3_power_off(st);
	return ret;
}

/* initialize_s3_host_interface() with CONFIG_QL_MICON_USE_EXTERNAL_SLEEPCLK */
static int eoss3_wait_osc(struct eoss3 *st)
{
	unsigned int i, locked = 0;
	u32 v;
	int ret;

	for (i = 0; i < 50; i++) {
		ret = ahb_read32(st, S3_AIP_OSC_STA_0, &v);
		if (ret)
			return ret;
		locked = (v & BIT(0)) ? locked + 1 : 0;
		if (locked >= 2)
			return 0;
		msleep(10);
	}
	return -ETIMEDOUT;
}

/* reset_sequence_exec() */
static int eoss3_reset_sequence(struct eoss3 *st)
{
	struct spi_controller *ctlr = st->spi->controller;
	u8 id = 0;
	int ret;

	eoss3_set_speed(st, st->speed_low);

	ret = eoss3_pins(st, st->pins_active);
	if (ret)
		return ret;
	ret = tlc_set_ahb_access(st);
	if (ret)
		return ret;

	mutex_lock(&st->bus_lock);
	ret = tlc_read_u8(st, TLC_DEVICE_ID, &id);
	mutex_unlock(&st->bus_lock);
	if (ret)
		return ret;
	if (id != TLC_DEVICE_ID_EOSS3)
		dev_warn(st->dev, "unexpected TLC device id %#x\n", id);

	/* reset_slave_mcu(): hold M4 */
	ret = ahb_write32(st, S3_MISC_POR_0, 0);
	if (ret)
		return ret;
	usleep_range(1000, 2000);

	/* CS is a strap while RST rises; keep the controller off the bus */
	gpiod_set_value_cansleep(st->reset, 1);
	spi_bus_lock(ctlr);
	eoss3_pins(st, st->pins_cs_low);
	usleep_range(1000, 2000);
	eoss3_pins(st, st->pins_cs_high);
	usleep_range(3000, 4000);
	gpiod_set_value_cansleep(st->reset, 0);
	usleep_range(3000, 4000);
	ret = eoss3_pins(st, st->pins_active);
	spi_bus_unlock(ctlr);
	if (ret)
		return ret;

	ret = tlc_set_ahb_access(st);
	if (ret)
		return ret;

	ret = eoss3_wait_osc(st);
	if (ret) {
		dev_err(st->dev, "oscillator did not lock\n");
		return ret;
	}

	eoss3_set_speed(st, st->speed_high);
	return 0;
}

/* --------------------------------------------------------- firmware */

struct qlfw {
	const u8 *sizes;	/* nsec x le32 */
	const u8 *data;		/* section payload */
	size_t data_len;
	const u8 *footer;	/* le32 bin crc, then nsec x (le32 addr, le32 crc) */
	unsigned int nsec;
};

/*
 * "#<size in words> <nsec> ...\n", nsec x le32 sizes, payload, footer.
 * The word count covers the size table and the payload (QLM4_Fw_Download()).
 */
static int qlfw_parse(struct eoss3 *st, const struct firmware *fw,
		      const char *name, struct qlfw *p)
{
	unsigned int words, nsec;
	const u8 *nl;
	size_t hdr, body;
	char line[64];

	if (fw->size < 2 || fw->data[0] != '#')
		goto bad;

	nl = memchr(fw->data, '\n', min_t(size_t, fw->size, 256));
	if (!nl)
		goto bad;
	hdr = nl - fw->data + 1;

	strscpy(line, (const char *)fw->data, min_t(size_t, hdr, sizeof(line)));
	if (sscanf(line, "#%u %u", &words, &nsec) != 2)
		goto bad;
	if (!nsec || nsec > 10)
		goto bad;

	body = (size_t)words * 4;
	if (body < nsec * 4 ||
	    hdr + body + 4 + 8 * nsec > fw->size)
		goto bad;

	p->nsec = nsec;
	p->sizes = fw->data + hdr;
	p->data = p->sizes + nsec * 4;
	p->data_len = body - nsec * 4;
	p->footer = p->sizes + body;
	return 0;
bad:
	dev_err(st->dev, "%s: bad image header\n", name);
	return -EINVAL;
}

static u32 qlfw_size(const struct qlfw *p, unsigned int i)
{
	return get_unaligned_le32(p->sizes + 4 * i);
}

/* CRC container read by the hub on CRC check: nsec, {addr, size, crc}... */
static int qlfw_write_crc(struct eoss3 *st, const struct qlfw *p, u32 dst)
{
	u8 buf[4 + 10 * 12];
	unsigned int i;

	put_unaligned_le32(p->nsec, buf);
	for (i = 0; i < p->nsec; i++) {
		u8 *e = buf + 4 + 12 * i;

		put_unaligned_le32(get_unaligned_le32(p->footer + 4 + 8 * i), e);
		put_unaligned_le32(qlfw_size(p, i), e + 4);
		put_unaligned_le32(get_unaligned_le32(p->footer + 8 + 8 * i), e + 8);
	}
	return ahb_write(st, dst, buf, 4 + 12 * p->nsec);
}

/* pre_fw_load(FFE_FW) in qlmcu.c */
static int eoss3_ffe_prepare(struct eoss3 *st)
{
	static const struct { u32 addr, val; } seq[] = {
		{ S3_CLK_CTRL_C_0,	0x204 },
		{ S3_CLK_SWITCH_FOR_C,	0 },
		{ S3_C01_CLK_GATE,	0x29f },
		{ S3_C08_X4_CLK_GATE,	0x1 },
		{ S3_C08_X1_CLK_GATE,	0xf },
		{ S3_FFE_SW_RESET,	0x3 },
		{ S3_FFE_SW_RESET,	0 },
	};
	unsigned int i;
	u32 v;
	int ret;

	ret = ahb_write32(st, S3_FFE_PWR_MODE_CFG, 0) ?:
	      ahb_write32(st, S3_FFE_PD_SRC_MASK_N, 0) ?:
	      ahb_write32(st, S3_FFE_WU_SRC_MASK_N, 0) ?:
	      ahb_write32(st, S3_FFE_FB_PF_SW_WU, 1);
	if (ret)
		return ret;

	for (i = 0; i < 100; i++) {
		ret = ahb_read32(st, S3_FFE_STATUS, &v);
		if (ret)
			return ret;
		if (v & BIT(0))
			break;
		usleep_range(100, 200);
	}
	if (!(v & BIT(0))) {
		dev_err(st->dev, "FFE did not wake up\n");
		return -ETIMEDOUT;
	}

	for (i = 0; i < ARRAY_SIZE(seq); i++) {
		ret = ahb_write32(st, seq[i].addr, seq[i].val);
		if (ret)
			return ret;
	}
	return 0;
}

/* QLFFE_Fw_Download(): export, DM, SM0, SM1, CM */
static int eoss3_load_ffe(struct eoss3 *st, const struct firmware *fw)
{
	static const u32 dst[5] = { 0, S3_FFE_DM0, S3_FFE_SM0, 0, S3_FFE_CM };
	const u8 *p;
	struct qlfw img;
	size_t total = 0;
	unsigned int i;
	int ret;

	ret = qlfw_parse(st, fw, FW_FFE_NAME, &img);
	if (ret)
		return ret;
	if (img.nsec != 5)
		return -EINVAL;
	for (i = 0; i < 5; i++)
		total += qlfw_size(&img, i);
	if (total != img.data_len)
		return -EINVAL;
	/* the X01A image has neither an export table nor SM1 */
	if (qlfw_size(&img, 0) || qlfw_size(&img, 3)) {
		dev_err(st->dev, "FFE export/SM1 sections not supported\n");
		return -EOPNOTSUPP;
	}

	ret = eoss3_ffe_prepare(st);
	if (ret)
		return ret;

	p = img.data;
	for (i = 0; i < 5; i++) {
		u32 sz = qlfw_size(&img, i);

		if (sz && dst[i]) {
			ret = ahb_write(st, dst[i], p, sz);
			if (ret)
				return ret;
		}
		p += sz;
	}

	return qlfw_write_crc(st, &img, S3_CRC_FFE_ADDR);
}

/*
 * QLM4_Fw_Download(). Stock writes words*4 bytes starting after the size
 * table and thereby also copies the first 16 bytes of the footer; only the
 * payload is written here.
 */
static int eoss3_load_m4(struct eoss3 *st, const struct firmware *fw)
{
	struct qlfw img;
	int ret;

	ret = qlfw_parse(st, fw, FW_M4_NAME, &img);
	if (ret)
		return ret;

	ret = ahb_write(st, S3_M4_SRAM, img.data, img.data_len);
	if (ret)
		return ret;

	return qlfw_write_crc(st, &img, S3_CRC_M4_ADDR);
}

/* firmware_chk() + check_crc_error() */
static int eoss3_firmware_check(struct eoss3 *st)
{
	u8 resp[4];
	int ret;

	ret = tlc_set_ahb_access(st);
	if (ret)
		return ret;

	ret = eoss3_hc_val(st, HC_SPI_SCALE, SPI_SCALE_ENABLED, 1);
	if (ret) {
		dev_err(st->dev, "SPI scale command failed: %d\n", ret);
		return ret;
	}

	ret = eoss3_hc(st, HC_CRC_CHECK, (const u8[4]){ 0 }, 4, resp, sizeof(resp));
	if (ret)
		return ret;
	if (resp[0] & 0x7f) {
		dev_err(st->dev, "firmware CRC error %#x\n", resp[0]);
		return -EBADMSG;
	}
	return 0;
}

static int eoss3_boot_once(struct eoss3 *st, const struct firmware *m4,
			   const struct firmware *ffe)
{
	int ret;

	ret = eoss3_power_on(st);
	if (ret)
		return ret;

	ret = eoss3_reset_sequence(st);
	if (ret)
		return ret;

	/* QLMCU_Fw_Download(): M4 held, FFE, M4, release */
	ret = ahb_write32(st, S3_MISC_POR_0, 0) ?:
	      eoss3_load_ffe(st, ffe) ?:
	      eoss3_load_m4(st, m4);
	if (ret)
		return ret;

	reinit_completion(&st->boot_done);
	enable_irq(st->irq);

	ret = ahb_write32(st, S3_MISC_POR_0, 1);
	if (ret)
		goto err_irq;

	if (!wait_for_completion_timeout(&st->boot_done,
					 msecs_to_jiffies(BOOT_TIMEOUT_MS))) {
		dev_err(st->dev, "no BOOT_DONE from hub\n");
		ret = -ETIMEDOUT;
		goto err_irq;
	}

	ret = eoss3_firmware_check(st);
	if (ret)
		goto err_irq;
	return 0;

err_irq:
	disable_irq(st->irq);
	return ret;
}

static int eoss3_boot(struct eoss3 *st)
{
	const struct firmware *m4, *ffe;
	unsigned int i;
	int ret;

	ret = request_firmware(&m4, FW_M4_NAME, st->dev);
	if (ret)
		return dev_err_probe(st->dev, ret, "%s\n", FW_M4_NAME);
	ret = request_firmware(&ffe, FW_FFE_NAME, st->dev);
	if (ret) {
		release_firmware(m4);
		return dev_err_probe(st->dev, ret, "%s\n", FW_FFE_NAME);
	}

	for (i = 0; i < BOOT_RETRIES; i++) {
		ret = eoss3_boot_once(st, m4, ffe);
		if (!ret)
			break;
		dev_warn(st->dev, "boot attempt %u failed: %d\n", i + 1, ret);
		eoss3_power_off(st);
		msleep(10);
	}

	release_firmware(ffe);
	release_firmware(m4);
	return ret;
}

/* ---------------------------------------------------- sensor control */

/* init_exec() / all_init(), set_all_dynamic_range(), set_all_measurement_mode() */
static int eoss3_sensors_init(struct eoss3 *st)
{
	unsigned int s;
	u8 resp[8];
	int ret;

	st->present = 0;
	for (s = 0; s < SNS_MAX; s++) {
		memset(resp, 0, sizeof(resp));
		ret = eoss3_hc(st, HC_SNS_INIT(s), NULL, 0, resp, sizeof(resp));
		if (ret == -ETIMEDOUT)
			return ret;
		/* HC errors for absent sensors are ignored by stock as well */
		if (!ret && resp[0])
			__set_bit(s, &st->present);
	}

	dev_info(st->dev, "sensors present: %s%s%s%s\n",
		 test_bit(SNS_ACCEL, &st->present) ? "accel " : "",
		 test_bit(SNS_MAGN, &st->present) ? "magn " : "",
		 test_bit(SNS_GYRO, &st->present) ? "gyro " : "",
		 test_bit(SNS_BARO, &st->present) ? "baro" : "");

	if (test_bit(SNS_ACCEL, &st->present))
		eoss3_hc_val(st, HC_SNS_RANGE(SNS_ACCEL), ACC_RANGE_4G, 1);
	if (test_bit(SNS_GYRO, &st->present))
		eoss3_hc_val(st, HC_SNS_RANGE(SNS_GYRO), GYRO_RANGE_2000DPS, 1);

	for (s = 0; s < SNS_MAX; s++) {
		if (s == SNS_MAGN || !test_bit(s, &st->present))
			continue;
		eoss3_hc_val(st, HC_SNS_MEAS_MODE(s), MEAS_MODE_LP, 1);
	}

	return st->present ? 0 : -ENODEV;
}

/* send_sensor_ctrl() for plain measurement, no fusion outputs */
static int eoss3_sensors_start(struct eoss3 *st)
{
	__le32 periods[SNS_MAX], calc[7];
	u32 mask = 0;
	unsigned int s;
	int ret;

	for (s = 0; s < SNS_MAX; s++) {
		periods[s] = cpu_to_le32(eoss3_period_ms[s]);
		if (test_bit(s, &st->present))
			mask |= BIT(s);
	}
	for (s = 0; s < 6; s++)
		calc[s] = cpu_to_le32(100);
	calc[6] = cpu_to_le32(min(eoss3_period_ms[SNS_MAGN], 100U));

	ret = eoss3_hc_val(st, HC_FTC_TIMER_PERIOD, 1, 4) ?:
	      eoss3_hc_val(st, HC_STC_TASK_PERIOD, 1, 4);
	if (ret)
		return ret;
	eoss3_hc(st, HC_STC_PROC_PERIOD, periods, sizeof(periods), NULL, 0);
	ret = eoss3_hc_val(st, HC_FAT_PERIOD, 240, 4) ?:
	      eoss3_hc_val(st, HC_M4AT_PERIOD, 240, 4);
	if (ret)
		return ret;
	eoss3_hc(st, HC_ASC_CALC_PERIOD, calc, sizeof(calc), NULL, 0);
	ret = eoss3_hc_val(st, HC_ASC_FFE_FUS_PERIOD, 100, 4) ?:
	      eoss3_hc_val(st, HC_ASC_M4_FUS_PERIOD, 100, 4);
	if (ret)
		return ret;

	for (s = 0; s < SNS_MAX; s++) {
		if (test_bit(s, &st->present))
			eoss3_hc_val(st, HC_SNS_ODR(s),
				     1000 / eoss3_period_ms[s], 2);
	}
	eoss3_hc_val(st, HC_SNS_MEAS_MODE(SNS_ACCEL), MEAS_MODE_LP, 1);

	eoss3_hc_val(st, HC_STC_ENABLE_PROC, mask, 4);
	eoss3_hc_val(st, HC_ASC_ENABLE_CALC, 0, 4);

	return eoss3_hc_val(st, HC_STC_ENABLE_TASK, 1, 1) ?:
	       eoss3_hc_val(st, HC_ASC_ENABLE_FFE_FUS, 1, 1) ?:
	       eoss3_hc_val(st, HC_FAT_ENABLE, 1, 1) ?:
	       eoss3_hc_val(st, HC_FTC_ENABLE_TIMER, 1, 1) ?:
	       eoss3_hc_val(st, HC_ASC_ENABLE_M4_FUS, 1, 1) ?:
	       eoss3_hc_val(st, HC_M4AT_ENABLE, 1, 1);
}

/* ---------------------------------------------------------------- IIO */

static const struct iio_mount_matrix *
eoss3_get_mount_matrix(const struct iio_dev *indio_dev,
		       const struct iio_chan_spec *chan)
{
	struct eoss3 *st = iio_priv(indio_dev);

	return &st->orientation;
}

static const struct iio_chan_spec_ext_info eoss3_ext_info[] = {
	IIO_MOUNT_MATRIX(IIO_SHARED_BY_DIR, eoss3_get_mount_matrix),
	{ }
};

#define EOSS3_AXIS(_type, _axis, _off) {				\
	.type = (_type),						\
	.modified = 1,							\
	.channel2 = IIO_MOD_##_axis,					\
	.address = (_off),						\
	.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),			\
	.info_mask_shared_by_type = BIT(IIO_CHAN_INFO_SCALE),		\
	.ext_info = eoss3_ext_info,					\
	.scan_index = -1,						\
}

#define EOSS3_3AXIS(_type, _off)					\
	EOSS3_AXIS(_type, X, (_off) + 0),				\
	EOSS3_AXIS(_type, Y, (_off) + 2),				\
	EOSS3_AXIS(_type, Z, (_off) + 4)

static const struct iio_chan_spec eoss3_accel_channels[] = {
	EOSS3_3AXIS(IIO_ACCEL, SNS_OFF_ACCEL),
};

static const struct iio_chan_spec eoss3_magn_channels[] = {
	EOSS3_3AXIS(IIO_MAGN, SNS_OFF_MAGN),
};

static const struct iio_chan_spec eoss3_gyro_channels[] = {
	EOSS3_3AXIS(IIO_ANGL_VEL, SNS_OFF_GYRO),
};

static const struct iio_chan_spec eoss3_press_channels[] = {
	{
		.type = IIO_PRESSURE,
		.address = SNS_OFF_PRESS,
		.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),
		.info_mask_shared_by_type = BIT(IIO_CHAN_INFO_SCALE),
		.scan_index = -1,
	},
};

static int eoss3_read_block(struct eoss3 *st, u8 *buf)
{
	int ret = ahb_read(st, S3_SNS_DATA_ADDR, buf, SNS_BLOCK_LEN);

	if (ret)
		return ret;
	if (buf[SNS_MARK0_OFF] != SNS_MARK0 || buf[SNS_MARK1_OFF] != SNS_MARK1)
		return -EBUSY;
	return 0;
}

static int eoss3_read_raw(struct iio_dev *indio_dev,
			  const struct iio_chan_spec *chan,
			  int *val, int *val2, long mask)
{
	struct eoss3 *st = iio_priv(indio_dev);
	u8 buf[SNS_BLOCK_LEN];
	int ret;

	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		mutex_lock(&st->data_lock);
		ret = eoss3_read_block(st, buf);
		mutex_unlock(&st->data_lock);
		if (ret)
			return ret;
		if (chan->type == IIO_PRESSURE)
			*val = get_unaligned_le32(buf + chan->address);
		else
			*val = (s16)get_unaligned_le16(buf + chan->address);
		return IIO_VAL_INT;

	case IIO_CHAN_INFO_SCALE:
		switch (chan->type) {
		case IIO_ACCEL:
			/* +-4 g, 0.122 mg/LSB */
			*val = 0;
			*val2 = 1196411;
			return IIO_VAL_INT_PLUS_NANO;
		case IIO_ANGL_VEL:
			/* +-2000 dps, 70 mdps/LSB */
			*val = 0;
			*val2 = 1221730;
			return IIO_VAL_INT_PLUS_NANO;
		case IIO_MAGN:
			/* 0.15 uT/LSB = 0.0015 gauss */
			*val = 0;
			*val2 = 1500;
			return IIO_VAL_INT_PLUS_MICRO;
		case IIO_PRESSURE:
			/* hPa * 4096 -> kPa */
			*val = 1;
			*val2 = 40960;
			return IIO_VAL_FRACTIONAL;
		default:
			return -EINVAL;
		}
	default:
		return -EINVAL;
	}
}

static const struct iio_info eoss3_iio_info = {
	.read_raw = eoss3_read_raw,
};

static int eoss3_build_channels(struct eoss3 *st, struct iio_dev *indio_dev)
{
	static const struct {
		enum eoss3_sensor s;
		const struct iio_chan_spec *ch;
		unsigned int n;
	} map[] = {
		{ SNS_ACCEL, eoss3_accel_channels, ARRAY_SIZE(eoss3_accel_channels) },
		{ SNS_GYRO, eoss3_gyro_channels, ARRAY_SIZE(eoss3_gyro_channels) },
		{ SNS_MAGN, eoss3_magn_channels, ARRAY_SIZE(eoss3_magn_channels) },
		{ SNS_BARO, eoss3_press_channels, ARRAY_SIZE(eoss3_press_channels) },
	};
	struct iio_chan_spec *chans;
	unsigned int i, n = 0;

	chans = devm_kcalloc(st->dev, 10, sizeof(*chans), GFP_KERNEL);
	if (!chans)
		return -ENOMEM;

	for (i = 0; i < ARRAY_SIZE(map); i++) {
		if (!test_bit(map[i].s, &st->present))
			continue;
		memcpy(chans + n, map[i].ch, map[i].n * sizeof(*chans));
		n += map[i].n;
	}

	indio_dev->channels = chans;
	indio_dev->num_channels = n;
	return 0;
}

/* -------------------------------------------------------------- probe */

static struct pinctrl_state *eoss3_get_pins(struct eoss3 *st, const char *name)
{
	struct pinctrl_state *s = pinctrl_lookup_state(st->pinctrl, name);

	if (IS_ERR(s))
		dev_err(st->dev, "missing pinctrl state \"%s\"\n", name);
	return s;
}

static void eoss3_shutdown_action(void *data)
{
	struct eoss3 *st = data;

	if (st->powered)
		disable_irq(st->irq);
	eoss3_power_off(st);
}

static int eoss3_probe(struct spi_device *spi)
{
	struct device *dev = &spi->dev;
	struct iio_dev *indio_dev;
	struct eoss3 *st;
	int ret;

	indio_dev = devm_iio_device_alloc(dev, sizeof(*st));
	if (!indio_dev)
		return -ENOMEM;

	st = iio_priv(indio_dev);
	st->spi = spi;
	st->dev = dev;
	mutex_init(&st->bus_lock);
	mutex_init(&st->hc_lock);
	mutex_init(&st->data_lock);
	init_completion(&st->hc_done);
	init_completion(&st->boot_done);

	st->tx = devm_kzalloc(dev, XFER_BUF_LEN, GFP_KERNEL);
	st->rx = devm_kzalloc(dev, XFER_BUF_LEN, GFP_KERNEL);
	if (!st->tx || !st->rx)
		return -ENOMEM;

	spi->mode = SPI_MODE_0;
	spi->bits_per_word = 8;
	ret = spi_setup(spi);
	if (ret)
		return ret;

	st->speed_high = spi->max_speed_hz ?: 19200000;
	st->speed_low = 1000000;
	of_property_read_u32(dev->of_node, "qcom,low-speed-hz", &st->speed_low);
	st->speed_hz = st->speed_low;

	st->vmicon18 = devm_regulator_get(dev, "vmicon18");
	if (IS_ERR(st->vmicon18))
		return PTR_ERR(st->vmicon18);
	st->vmicon11 = devm_regulator_get(dev, "vmicon11");
	if (IS_ERR(st->vmicon11))
		return PTR_ERR(st->vmicon11);
	st->vsensor18 = devm_regulator_get(dev, "vsensor18");
	if (IS_ERR(st->vsensor18))
		return PTR_ERR(st->vsensor18);

	st->reset = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(st->reset))
		return dev_err_probe(dev, PTR_ERR(st->reset), "reset gpio\n");
	st->host_intr = devm_gpiod_get(dev, "host-intr", GPIOD_OUT_LOW);
	if (IS_ERR(st->host_intr))
		return dev_err_probe(dev, PTR_ERR(st->host_intr), "host-intr gpio\n");
	st->dev_intr = devm_gpiod_get(dev, "device-intr", GPIOD_IN);
	if (IS_ERR(st->dev_intr))
		return dev_err_probe(dev, PTR_ERR(st->dev_intr), "device-intr gpio\n");

	st->pinctrl = devm_pinctrl_get(dev);
	if (IS_ERR(st->pinctrl))
		return PTR_ERR(st->pinctrl);
	st->pins_off = eoss3_get_pins(st, "default");
	st->pins_cs_low = eoss3_get_pins(st, "cs-low");
	st->pins_cs_high = eoss3_get_pins(st, "cs-high");
	st->pins_active = eoss3_get_pins(st, "active");
	if (IS_ERR(st->pins_off) || IS_ERR(st->pins_cs_low) ||
	    IS_ERR(st->pins_cs_high) || IS_ERR(st->pins_active))
		return -EINVAL;

	ret = iio_read_mount_matrix(dev, &st->orientation);
	if (ret)
		return ret;

	st->irq = gpiod_to_irq(st->dev_intr);
	if (st->irq < 0)
		return st->irq;
	ret = devm_request_threaded_irq(dev, st->irq, NULL, eoss3_irq_thread,
					IRQF_TRIGGER_RISING | IRQF_ONESHOT |
					IRQF_NO_AUTOEN, "eoss3-shub", st);
	if (ret)
		return ret;

	ret = devm_add_action_or_reset(dev, eoss3_shutdown_action, st);
	if (ret)
		return ret;

	ret = eoss3_boot(st);
	if (ret)
		return ret;

	ret = eoss3_sensors_init(st);
	if (ret)
		return dev_err_probe(dev, ret, "sensor init failed\n");

	ret = eoss3_sensors_start(st);
	if (ret)
		return dev_err_probe(dev, ret, "sensor start failed\n");

	ret = eoss3_build_channels(st, indio_dev);
	if (ret)
		return ret;

	indio_dev->name = "eoss3-shub";
	indio_dev->info = &eoss3_iio_info;
	indio_dev->modes = INDIO_DIRECT_MODE;

	return devm_iio_device_register(dev, indio_dev);
}

static const struct of_device_id eoss3_of_match[] = {
	{ .compatible = "kyocera,eoss3-sensor-hub" },
	{ }
};
MODULE_DEVICE_TABLE(of, eoss3_of_match);

static const struct spi_device_id eoss3_spi_id[] = {
	{ "eoss3-sensor-hub" },
	{ }
};
MODULE_DEVICE_TABLE(spi, eoss3_spi_id);

static struct spi_driver eoss3_driver = {
	.driver = {
		.name = "eoss3-shub",
		.of_match_table = eoss3_of_match,
	},
	.probe = eoss3_probe,
	.id_table = eoss3_spi_id,
};
module_spi_driver(eoss3_driver);

MODULE_FIRMWARE(FW_M4_NAME);
MODULE_FIRMWARE(FW_FFE_NAME);
MODULE_DESCRIPTION("QuickLogic EOS S3 sensor hub (Kyocera firmware), draft");
MODULE_LICENSE("GPL");
