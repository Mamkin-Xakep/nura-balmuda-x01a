// SPDX-License-Identifier: GPL-2.0-only
/*
 * BALMUDA Phone (X01A) camera slot probe.
 *
 * Powers a camera slot the way the stock cam_sensor driver does and scans
 * the CCI bus for devices, printing OmniVision (0x300a), Sony/Samsung
 * (0x0016) and generic (0x0000) chip ID registers. Diagnostic only.
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/regulator/consumer.h>

static int camprobe_read(struct i2c_adapter *adap, u16 addr, u16 reg,
			 u8 *buf, int len)
{
	u8 r[2] = { reg >> 8, reg & 0xff };
	struct i2c_msg msgs[2] = {
		{ .addr = addr, .flags = 0, .len = 2, .buf = r },
		{ .addr = addr, .flags = I2C_M_RD, .len = len, .buf = buf },
	};

	return i2c_transfer(adap, msgs, 2) == 2 ? 0 : -EIO;
}

static int camprobe_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct regulator *vio, *bob;
	struct gpio_descs *en;
	struct gpio_desc *reset;
	struct clk *mclk;
	int addr, ret, found = 0;

	vio = devm_regulator_get(dev, "vio");
	bob = devm_regulator_get(dev, "bob");
	if (IS_ERR(vio) || IS_ERR(bob))
		return dev_err_probe(dev, -EINVAL, "supplies\n");

	en = devm_gpiod_get_array_optional(dev, "enable", GPIOD_OUT_LOW);
	if (IS_ERR(en))
		return dev_err_probe(dev, PTR_ERR(en), "enable gpios\n");
	reset = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(reset))
		return dev_err_probe(dev, PTR_ERR(reset), "reset gpio\n");
	mclk = devm_clk_get(dev, NULL);
	if (IS_ERR(mclk))
		return dev_err_probe(dev, PTR_ERR(mclk), "mclk\n");

	ret = regulator_enable(vio);
	if (ret)
		return ret;
	ret = regulator_enable(bob);
	if (ret)
		goto off_vio;
	usleep_range(1000, 2000);

	if (en) {
		for (int i = 0; i < en->ndescs; i++) {
			gpiod_set_value_cansleep(en->desc[i], 1);
			usleep_range(1000, 2000);
		}
	}

	ret = clk_set_rate(mclk, 24000000);
	if (!ret)
		ret = clk_prepare_enable(mclk);
	if (ret) {
		dev_err(dev, "mclk enable: %d\n", ret);
		goto off_en;
	}
	usleep_range(2000, 3000);
	gpiod_set_value_cansleep(reset, 0);
	msleep(20);

	for (addr = 0x08; addr < 0x78; addr++) {
		u8 id[3] = {}, sid[2] = {}, gid[2] = {};
		bool ov, sony, gen;

		ov = !camprobe_read(client->adapter, addr, 0x300a, id, 3);
		sony = !camprobe_read(client->adapter, addr, 0x0016, sid, 2);
		gen = !camprobe_read(client->adapter, addr, 0x0000, gid, 2);
		if (!ov && !sony && !gen)
			continue;
		found++;
		dev_info(dev, "addr 0x%02x: 300a=%s%02x%02x%02x 0016=%s%02x%02x 0000=%s%02x%02x\n",
			 addr, ov ? "" : "!", id[0], id[1], id[2],
			 sony ? "" : "!", sid[0], sid[1],
			 gen ? "" : "!", gid[0], gid[1]);
	}
	dev_info(dev, "scan done, %d device(s)\n", found);

	gpiod_set_value_cansleep(reset, 1);
	clk_disable_unprepare(mclk);
off_en:
	if (en)
		for (int i = en->ndescs - 1; i >= 0; i--)
			gpiod_set_value_cansleep(en->desc[i], 0);
	regulator_disable(bob);
off_vio:
	regulator_disable(vio);
	return 0;
}

static const struct of_device_id camprobe_of_match[] = {
	{ .compatible = "balmuda,x01a-camprobe" },
	{ }
};
MODULE_DEVICE_TABLE(of, camprobe_of_match);

static struct i2c_driver camprobe_driver = {
	.driver = {
		.name = "x01a-camprobe",
		.of_match_table = camprobe_of_match,
	},
	.probe = camprobe_probe,
};
module_i2c_driver(camprobe_driver);

MODULE_DESCRIPTION("BALMUDA X01A camera slot probe");
MODULE_LICENSE("GPL");
