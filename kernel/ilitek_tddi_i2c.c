// SPDX-License-Identifier: GPL-2.0-only
/*
 * ILITEK TDDI (ILI7807S/ILI9882 family) I2C touchscreen, "P5" protocol,
 * with the firmware already in the controller flash.
 *
 * Protocol reverse-read from the BALMUDA/Kyocera downstream ilitek_v3 driver.
 */

#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/input.h>
#include <linux/input/mt.h>
#include <linux/input/touchscreen.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/regulator/consumer.h>

#define P5_READ_DATA_CTRL	0xf6
#define P5_GET_TP_INFO		0x20
#define P5_GET_FW_VERSION	0x21
#define P5_GET_PROTOCOL_VER	0x22
#define P5_GET_PANEL_INFO	0x29
#define P5_GET_REPORT_FORMAT	0x37
#define P5_MODE_CONTROL		0xf0
#define P5_DATA_FORMAT_DEMO	0x00

#define P5_DEMO_PACKET_ID	0x5a
#define P5_DEMO_AXIS_ID		0x5b

#define P5_MAX_FINGERS		10
#define P5_INFO_LEN		3
#define P5_LEN_LOW		43
#define P5_LEN_LOW_CUSTOMER	(62 + 50)
#define P5_LEN_HIGH		72
#define P5_CUSTOMER_LEN		50
#define P5_LOW_RES_MAX		2048
#define P5_CUSTOMER_OFF		0x1f

struct ili_tddi {
	struct i2c_client *client;
	struct input_dev *input;
	struct gpio_desc *reset;
	struct regulator_bulk_data supplies[2];
	struct touchscreen_properties prop;
	bool high_res;
	bool customer;
	bool trans_xy;
	unsigned int max_x, max_y;
	int pkt_len;
	u8 buf[P5_LEN_HIGH + P5_CUSTOMER_LEN];
};

static int ili_write(struct ili_tddi *ts, const u8 *buf, int len)
{
	int ret = i2c_master_send(ts->client, buf, len);

	usleep_range(1000, 1500);
	return ret == len ? 0 : (ret < 0 ? ret : -EIO);
}

static int ili_read(struct ili_tddi *ts, u8 *buf, int len)
{
	int ret = i2c_master_recv(ts->client, buf, len);

	return ret == len ? 0 : (ret < 0 ? ret : -EIO);
}

/* "F6 <cmd>" announces the read, then "<cmd>" and read the answer. */
static int ili_query(struct ili_tddi *ts, u8 cmd, u8 *buf, int len, bool pre)
{
	u8 pre_cmd[2] = { P5_READ_DATA_CTRL, cmd };
	int ret;

	if (pre) {
		ret = ili_write(ts, pre_cmd, sizeof(pre_cmd));
		if (ret)
			return ret;
	}
	ret = ili_write(ts, &cmd, 1);
	if (ret)
		return ret;
	ret = ili_read(ts, buf, len);
	if (ret)
		return ret;
	return buf[0] == cmd ? 0 : -EPROTO;
}

static void ili_hw_reset(struct ili_tddi *ts)
{
	if (!ts->reset)
		return;
	gpiod_set_value_cansleep(ts->reset, 0);
	usleep_range(1000, 1500);
	gpiod_set_value_cansleep(ts->reset, 1);
	usleep_range(5000, 6000);
	gpiod_set_value_cansleep(ts->reset, 0);
	msleep(40);
}

static int ili_read_info(struct ili_tddi *ts)
{
	struct device *dev = &ts->client->dev;
	u8 b[16];
	int ret;

	ret = ili_query(ts, P5_GET_PROTOCOL_VER, b, 4, true);
	if (ret)
		return ret;
	dev_info(dev, "protocol %u.%u.%u\n", b[1], b[2], b[3]);

	if (!ili_query(ts, P5_GET_FW_VERSION, b, 9, true))
		dev_info(dev, "firmware %u.%u.%u.%u, MP %u.%u.%u.%u\n",
			 b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8]);

	ret = ili_query(ts, P5_GET_TP_INFO, b, 14, true);
	if (ret)
		return ret;
	ts->max_x = b[4] << 8 | b[3];
	ts->max_y = b[6] << 8 | b[5];
	dev_info(dev, "tp info: max %ux%u, channels %ux%u\n",
		 ts->max_x, ts->max_y, b[7], b[8]);

	if (!ili_query(ts, P5_GET_PANEL_INFO, b, 6, true)) {
		ts->trans_xy = b[5];
		dev_info(dev, "panel %ux%u, trans_xy %u\n",
			 b[1] << 8 | b[2], b[3] << 8 | b[4], b[5]);
		if (ts->trans_xy) {
			ts->max_x = b[1] << 8 | b[2];
			ts->max_y = b[3] << 8 | b[4];
		}
	}

	if (!ili_query(ts, P5_GET_REPORT_FORMAT, b, 2, true)) {
		ts->high_res = (b[1] & 0x07) == 1;
		ts->customer = (b[1] >> 3) != P5_CUSTOMER_OFF;
	}
	if (!ts->trans_xy && !ts->high_res)
		ts->max_x = ts->max_y = P5_LOW_RES_MAX;
	if (!ts->max_x || !ts->max_y)
		ts->max_x = ts->max_y = P5_LOW_RES_MAX;

	if (ts->high_res)
		ts->pkt_len = P5_LEN_HIGH + (ts->customer ? P5_CUSTOMER_LEN : 0);
	else
		ts->pkt_len = ts->customer ? P5_LEN_LOW_CUSTOMER : P5_LEN_LOW;
	dev_info(dev, "report: %s resolution, customer %s, packet %d bytes, range %ux%u\n",
		 ts->high_res ? "high" : "low", ts->customer ? "on" : "off",
		 ts->pkt_len, ts->max_x, ts->max_y);
	return 0;
}

static int ili_start(struct ili_tddi *ts)
{
	static const u8 demo[2] = { P5_MODE_CONTROL, P5_DATA_FORMAT_DEMO };

	return ili_write(ts, demo, sizeof(demo));
}

static irqreturn_t ili_irq(int irq, void *data)
{
	struct ili_tddi *ts = data;
	struct device *dev = &ts->client->dev;
	u8 *b = ts->buf, sum = 0;
	int i, off, stride;

	if (ili_read(ts, b, ts->pkt_len))
		return IRQ_HANDLED;

	for (i = 0; i < ts->pkt_len - 1; i++)
		sum += b[i];
	sum = -sum;
	if (sum != b[ts->pkt_len - 1]) {
		dev_dbg_ratelimited(dev, "bad checksum %02x != %02x (id %02x)\n",
				    sum, b[ts->pkt_len - 1], b[0]);
		return IRQ_HANDLED;
	}
	if (b[0] != P5_DEMO_PACKET_ID && b[0] != P5_DEMO_AXIS_ID) {
		dev_dbg_ratelimited(dev, "packet id %02x\n", b[0]);
		return IRQ_HANDLED;
	}

	off = 1 + ((ts->high_res || ts->customer) ? P5_INFO_LEN : 0);
	stride = ts->high_res ? 5 : 4;

	for (i = 0; i < P5_MAX_FINGERS; i++) {
		u8 *p = b + off + stride * i;
		unsigned int x, y;
		bool down;

		if (ts->high_res) {
			down = !(p[0] == 0xff && p[1] == 0xff && p[2] == 0xff && p[3] == 0xff);
			x = p[0] << 8 | p[1];
			y = p[2] << 8 | p[3];
		} else {
			down = !(p[0] == 0xff && p[1] == 0xff && p[2] == 0xff);
			x = (p[0] & 0xf0) << 4 | p[1];
			y = (p[0] & 0x0f) << 8 | p[2];
		}

		input_mt_slot(ts->input, i);
		input_mt_report_slot_state(ts->input, MT_TOOL_FINGER, down);
		if (down)
			touchscreen_report_pos(ts->input, &ts->prop, x, y, true);
	}
	input_mt_sync_frame(ts->input);
	input_sync(ts->input);
	return IRQ_HANDLED;
}

static void ili_power_off(void *data)
{
	struct ili_tddi *ts = data;

	regulator_bulk_disable(ARRAY_SIZE(ts->supplies), ts->supplies);
}

static int ili_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct ili_tddi *ts;
	int ret;

	ts = devm_kzalloc(dev, sizeof(*ts), GFP_KERNEL);
	if (!ts)
		return -ENOMEM;
	ts->client = client;
	i2c_set_clientdata(client, ts);

	ts->supplies[0].supply = "vdd";
	ts->supplies[1].supply = "vccio";
	ret = devm_regulator_bulk_get(dev, ARRAY_SIZE(ts->supplies), ts->supplies);
	if (ret)
		return dev_err_probe(dev, ret, "failed to get supplies\n");
	ret = regulator_bulk_enable(ARRAY_SIZE(ts->supplies), ts->supplies);
	if (ret)
		return ret;
	ret = devm_add_action_or_reset(dev, ili_power_off, ts);
	if (ret)
		return ret;

	/* Leave the line as the bootloader set it; reset only when needed. */
	ts->reset = devm_gpiod_get_optional(dev, "reset", GPIOD_ASIS);
	if (IS_ERR(ts->reset))
		return dev_err_probe(dev, PTR_ERR(ts->reset), "failed to get reset gpio\n");
	if (ts->reset)
		gpiod_direction_output(ts->reset, 0);
	msleep(20);

	ret = ili_read_info(ts);
	if (ret) {
		dev_info(dev, "no answer (%d), resetting the controller\n", ret);
		ili_hw_reset(ts);
		ret = ili_read_info(ts);
		if (ret)
			return dev_err_probe(dev, ret, "controller does not answer\n");
	}

	ts->input = devm_input_allocate_device(dev);
	if (!ts->input)
		return -ENOMEM;
	ts->input->name = "ILITEK TDDI Touchscreen";
	ts->input->id.bustype = BUS_I2C;
	input_set_abs_params(ts->input, ABS_MT_POSITION_X, 0, ts->max_x - 1, 0, 0);
	input_set_abs_params(ts->input, ABS_MT_POSITION_Y, 0, ts->max_y - 1, 0, 0);
	touchscreen_parse_properties(ts->input, true, &ts->prop);
	ret = input_mt_init_slots(ts->input, P5_MAX_FINGERS,
				  INPUT_MT_DIRECT | INPUT_MT_DROP_UNUSED);
	if (ret)
		return ret;
	ret = input_register_device(ts->input);
	if (ret)
		return ret;

	ret = ili_start(ts);
	if (ret)
		dev_warn(dev, "failed to select demo report format: %d\n", ret);

	return devm_request_threaded_irq(dev, client->irq, NULL, ili_irq,
					 IRQF_ONESHOT, dev_name(dev), ts);
}

static const struct of_device_id ili_of_match[] = {
	{ .compatible = "ilitek,ili7807s-tddi" },
	{ }
};
MODULE_DEVICE_TABLE(of, ili_of_match);

static const struct i2c_device_id ili_id[] = {
	{ "ili7807s-tddi" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, ili_id);

static struct i2c_driver ili_driver = {
	.driver = {
		.name = "ilitek-tddi-i2c",
		.of_match_table = ili_of_match,
	},
	.probe = ili_probe,
	.id_table = ili_id,
};
module_i2c_driver(ili_driver);

MODULE_DESCRIPTION("ILITEK TDDI I2C touchscreen (P5 protocol)");
MODULE_LICENSE("GPL");
