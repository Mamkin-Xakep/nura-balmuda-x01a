// SPDX-License-Identifier: GPL-2.0
/*
 * OmniVision OV48B 48MP quad-Bayer image sensor driver
 *
 * Register settings were taken from the Qualcomm CamX sensor module of the
 * BALMUDA Phone (X01A). Timing data was cross-checked against the
 * MediaTek ov48b_mipi_raw driver.
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>
#include <linux/units.h>

#include <media/v4l2-cci.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fwnode.h>
#include <media/v4l2-mediabus.h>

#include "ov48b-regs.h"

#define OV48B_XCLK_FREQ			(24 * HZ_PER_MHZ)

/*
 * Bayer order of the output with the vendor flip settings (and with the
 * flip controls at their default values, see ov48b_update_flip()).
 */
#define OV48B_MBUS_CODE			MEDIA_BUS_FMT_SBGGR10_1X10

#define OV48B_REG_SOFTWARE_RESET	CCI_REG8(0x0103)
#define OV48B_REG_MODE_SELECT		CCI_REG8(0x0100)
#define OV48B_MODE_STANDBY		0x00
#define OV48B_MODE_STREAMING		0x01

#define OV48B_REG_CHIP_ID		CCI_REG24(0x300a)
#define OV48B_CHIP_ID			0x564842

/* Exposure, in lines */
#define OV48B_REG_EXPOSURE		CCI_REG24(0x3500)
#define OV48B_EXPOSURE_MIN		4
#define OV48B_EXPOSURE_STEP		1
#define OV48B_EXPOSURE_MARGIN		22

/* Analogue gain, 1x = 0x100, bit 0 is ignored */
#define OV48B_REG_ANALOGUE_GAIN		CCI_REG16(0x3508)
#define OV48B_ANA_GAIN_MIN		0x100
#define OV48B_ANA_GAIN_MAX		0xf80
#define OV48B_ANA_GAIN_STEP		1
#define OV48B_ANA_GAIN_DEFAULT		0x100

/* Digital gain, 1x = 0x400, stored in 0x350a[3:0]:0x350b[7:0]:0x350c[7:6] */
#define OV48B_REG_DIGITAL_GAIN		CCI_REG24(0x350a)
#define OV48B_DGTL_GAIN_SHIFT		6
#define OV48B_DGTL_GAIN_MIN		0x400
#define OV48B_DGTL_GAIN_MAX		0x3fff
#define OV48B_DGTL_GAIN_STEP		1
#define OV48B_DGTL_GAIN_DEFAULT		0x400

#define OV48B_REG_HTS			CCI_REG16(0x380c)
#define OV48B_REG_VTS			CCI_REG16(0x380e)
#define OV48B_VTS_MAX			0xffff

#define OV48B_REG_X_OFFSET		CCI_REG8(0x3811)
#define OV48B_REG_Y_OFFSET		CCI_REG8(0x3813)

#define OV48B_REG_FORMAT1		CCI_REG8(0x3820)
#define OV48B_FORMAT1_VFLIP		BIT(2)
#define OV48B_REG_FORMAT2		CCI_REG8(0x3821)
#define OV48B_FORMAT2_HFLIP		BIT(2)

#define OV48B_REG_ISP_CTRL0		CCI_REG8(0x5000)
#define OV48B_REG_ISP_CTRL1		CCI_REG8(0x5001)
#define OV48B_REG_ISP_CTRL2		CCI_REG8(0x5002)
#define OV48B_ISP_CTRL2_DEFAULT		0x9e
#define OV48B_REG_TEST_PATTERN		CCI_REG8(0x5081)
#define OV48B_TEST_PATTERN_ENABLE	BIT(0)

/*
 * The sensor core (HTS/VTS) runs from a 115.2 MHz clock in all modes:
 * fps = 115200000 / (HTS * VTS).
 */
#define OV48B_SCLK			115200000ULL

/* Pixel array */
#define OV48B_NATIVE_WIDTH		8032
#define OV48B_NATIVE_HEIGHT		6032
#define OV48B_PIXEL_ARRAY_LEFT		16
#define OV48B_PIXEL_ARRAY_TOP		16
#define OV48B_PIXEL_ARRAY_WIDTH		8000
#define OV48B_PIXEL_ARRAY_HEIGHT	6000

#define OV48B_NUM_LANES			4
#define OV48B_BPP			10

enum {
	OV48B_LINK_FREQ_595MHZ_IDX,
	OV48B_LINK_FREQ_730MHZ_IDX,
};

/*
 * 1190.4 Mbps/lane (PLL 0x0305 = 0xf8) for the binned modes, CamX reports
 * 476 MHz output pixel clock, i.e. 595 MHz.
 * 1459.2 Mbps/lane (PLL 0x0304/0x0305 = 0x130) for the full resolution mode.
 */
static const s64 ov48b_link_freq_menu[] = {
	[OV48B_LINK_FREQ_595MHZ_IDX] = 595000000,
	[OV48B_LINK_FREQ_730MHZ_IDX] = 729600000,
};

static const char * const ov48b_test_pattern_menu[] = {
	"Disabled",
	"Color Bars",
};

static const char * const ov48b_supply_names[] = {
	"dovdd",	/* Digital I/O (1.8V) */
	"avdd",		/* Analog (2.8V) */
	"dvdd",		/* Digital core */
};

#define OV48B_NUM_SUPPLIES ARRAY_SIZE(ov48b_supply_names)

struct ov48b_reg_list {
	unsigned int num_regs;
	const struct cci_reg_sequence *regs;
};

struct ov48b_mode {
	u32 width;
	u32 height;
	/* Analogue crop rectangle in pixel array coordinates */
	struct v4l2_rect crop;

	unsigned int link_freq_idx;
	/* HTS register value, in sensor clock units */
	u32 hts;
	u32 vts_def;
	u32 exposure_def;

	/* Register values of the mode tables needed by the controls */
	u8 format1;
	u8 format2;
	u8 x_offset;
	u8 y_offset;
	/* Window offset adjustment keeping the Bayer order when flipping */
	s8 hflip_x_adj;
	s8 vflip_y_adj;
	u8 isp_ctrl0;
	u8 isp_ctrl1;

	struct ov48b_reg_list reg_list;
};

/*
 * The 8000x6000 mode must stay last: it is only exposed when the 729.6 MHz
 * link frequency is listed in the firmware.
 */
static const struct ov48b_mode ov48b_modes[] = {
	{
		.width = 4000,
		.height = 3000,
		.crop = {
			.left = OV48B_PIXEL_ARRAY_LEFT,
			.top = OV48B_PIXEL_ARRAY_TOP,
			.width = 8000,
			.height = 6000,
		},
		.link_freq_idx = OV48B_LINK_FREQ_595MHZ_IDX,
		.hts = 1200,
		.vts_def = 3200,
		.exposure_def = 0x0b68,
		.format1 = 0x06,
		.format2 = 0x02,
		.x_offset = 0x08,
		.y_offset = 0x09,
		.hflip_x_adj = 1,
		.vflip_y_adj = -1,
		.isp_ctrl0 = 0xcd,
		.isp_ctrl1 = 0x23,
		.reg_list = {
			.num_regs = ARRAY_SIZE(ov48b_4000x3000_regs),
			.regs = ov48b_4000x3000_regs,
		},
	},
	{
		.width = 2000,
		.height = 1500,
		.crop = {
			.left = OV48B_PIXEL_ARRAY_LEFT,
			.top = OV48B_PIXEL_ARRAY_TOP,
			.width = 8000,
			.height = 6000,
		},
		.link_freq_idx = OV48B_LINK_FREQ_595MHZ_IDX,
		.hts = 768,
		.vts_def = 2500,
		.exposure_def = 0x0649,
		.format1 = 0x07,
		.format2 = 0x10,
		.x_offset = 0x04,
		.y_offset = 0x05,
		.hflip_x_adj = 1,
		.vflip_y_adj = 1,
		.isp_ctrl0 = 0xa9,
		.isp_ctrl1 = 0x03,
		.reg_list = {
			.num_regs = ARRAY_SIZE(ov48b_2000x1500_regs),
			.regs = ov48b_2000x1500_regs,
		},
	},
	{
		.width = 1920,
		.height = 1080,
		.crop = {
			.left = OV48B_PIXEL_ARRAY_LEFT + 160,
			.top = OV48B_PIXEL_ARRAY_TOP + 848,
			.width = 7712,
			.height = 4336,
		},
		.link_freq_idx = OV48B_LINK_FREQ_595MHZ_IDX,
		.hts = 768,
		.vts_def = 1250,
		.exposure_def = 0x0460,
		.format1 = 0x07,
		.format2 = 0x10,
		.x_offset = 0x04,
		.y_offset = 0x03,
		.hflip_x_adj = 1,
		.vflip_y_adj = 1,
		.isp_ctrl0 = 0xa9,
		.isp_ctrl1 = 0x03,
		.reg_list = {
			.num_regs = ARRAY_SIZE(ov48b_1920x1080_regs),
			.regs = ov48b_1920x1080_regs,
		},
	},
	{
		.width = 8000,
		.height = 6000,
		.crop = {
			.left = OV48B_PIXEL_ARRAY_LEFT,
			.top = OV48B_PIXEL_ARRAY_TOP,
			.width = 8000,
			.height = 6000,
		},
		.link_freq_idx = OV48B_LINK_FREQ_730MHZ_IDX,
		.hts = 1872,
		.vts_def = 6152,
		.exposure_def = 0x16f4,
		.format1 = 0x04,
		.format2 = 0x02,
		.x_offset = 0x10,
		.y_offset = 0x11,
		.hflip_x_adj = 1,
		.vflip_y_adj = -1,
		.isp_ctrl0 = 0xcb,
		.isp_ctrl1 = 0x43,
		.reg_list = {
			.num_regs = ARRAY_SIZE(ov48b_8000x6000_regs),
			.regs = ov48b_8000x6000_regs,
		},
	},
};

struct ov48b {
	struct v4l2_subdev sd;
	struct media_pad pad;

	struct regmap *regmap;
	struct clk *xclk;
	struct gpio_desc *reset_gpio;
	struct regulator_bulk_data supplies[OV48B_NUM_SUPPLIES];
	struct regulator *afvdd;

	/* Number of modes usable with the firmware link frequencies */
	unsigned int num_modes;

	struct v4l2_ctrl_handler ctrl_handler;
	struct v4l2_ctrl *link_freq;
	struct v4l2_ctrl *pixel_rate;
	struct v4l2_ctrl *exposure;
	struct v4l2_ctrl *vblank;
	struct v4l2_ctrl *hblank;
	struct v4l2_ctrl *hflip;
	struct v4l2_ctrl *vflip;

	/* Common registers need to be written after each power up */
	bool init_done;
};

static inline struct ov48b *to_ov48b(struct v4l2_subdev *sd)
{
	return container_of(sd, struct ov48b, sd);
}

static u64 ov48b_pixel_rate(const struct ov48b_mode *mode)
{
	return div_u64(ov48b_link_freq_menu[mode->link_freq_idx] * 2 *
		       OV48B_NUM_LANES, OV48B_BPP);
}

/* Line length in pixel rate units */
static u32 ov48b_llp(const struct ov48b_mode *mode)
{
	return DIV_ROUND_CLOSEST_ULL(mode->hts * ov48b_pixel_rate(mode),
				     OV48B_SCLK);
}

static const struct ov48b_mode *
ov48b_find_mode(struct ov48b *ov48b, u32 width, u32 height)
{
	unsigned int i;

	for (i = 0; i < ov48b->num_modes; i++)
		if (ov48b_modes[i].width == width &&
		    ov48b_modes[i].height == height)
			return &ov48b_modes[i];

	return &ov48b_modes[0];
}

/* -----------------------------------------------------------------------------
 * Controls
 */

static int ov48b_update_flip(struct ov48b *ov48b,
			     const struct ov48b_mode *mode)
{
	bool hflip = ov48b->hflip->val;
	bool vflip = ov48b->vflip->val;
	int ret = 0;

	/*
	 * The vendor settings use different flip bits per mode. The controls
	 * toggle the flip relative to them, and shift the readout window by
	 * one pixel to keep the Bayer order unchanged.
	 */
	cci_write(ov48b->regmap, OV48B_REG_FORMAT1,
		  mode->format1 ^ (vflip ? OV48B_FORMAT1_VFLIP : 0), &ret);
	cci_write(ov48b->regmap, OV48B_REG_FORMAT2,
		  mode->format2 ^ (hflip ? OV48B_FORMAT2_HFLIP : 0), &ret);
	cci_write(ov48b->regmap, OV48B_REG_X_OFFSET,
		  mode->x_offset + (hflip ? mode->hflip_x_adj : 0), &ret);
	cci_write(ov48b->regmap, OV48B_REG_Y_OFFSET,
		  mode->y_offset + (vflip ? mode->vflip_y_adj : 0), &ret);

	return ret;
}

static int ov48b_update_test_pattern(struct ov48b *ov48b,
				     const struct ov48b_mode *mode, u32 pattern)
{
	int ret = 0;

	if (pattern) {
		cci_write(ov48b->regmap, OV48B_REG_ISP_CTRL0, 0x81, &ret);
		cci_write(ov48b->regmap, OV48B_REG_ISP_CTRL1, 0x00, &ret);
		cci_write(ov48b->regmap, OV48B_REG_ISP_CTRL2, 0x92, &ret);
		cci_write(ov48b->regmap, OV48B_REG_TEST_PATTERN,
			  OV48B_TEST_PATTERN_ENABLE, &ret);
	} else {
		cci_write(ov48b->regmap, OV48B_REG_ISP_CTRL0,
			  mode->isp_ctrl0, &ret);
		cci_write(ov48b->regmap, OV48B_REG_ISP_CTRL1,
			  mode->isp_ctrl1, &ret);
		cci_write(ov48b->regmap, OV48B_REG_ISP_CTRL2,
			  OV48B_ISP_CTRL2_DEFAULT, &ret);
		cci_write(ov48b->regmap, OV48B_REG_TEST_PATTERN, 0, &ret);
	}

	return ret;
}

static int ov48b_set_ctrl(struct v4l2_ctrl *ctrl)
{
	struct ov48b *ov48b = container_of(ctrl->handler, struct ov48b,
					   ctrl_handler);
	struct device *dev = ov48b->sd.dev;
	const struct v4l2_mbus_framefmt *format;
	const struct ov48b_mode *mode;
	struct v4l2_subdev_state *state;
	int ret = 0;

	state = v4l2_subdev_get_locked_active_state(&ov48b->sd);
	format = v4l2_subdev_state_get_format(state, 0);
	mode = ov48b_find_mode(ov48b, format->width, format->height);

	if (ctrl->id == V4L2_CID_VBLANK) {
		int exposure_max = format->height + ctrl->val -
				   OV48B_EXPOSURE_MARGIN;

		ret = __v4l2_ctrl_modify_range(ov48b->exposure,
					       ov48b->exposure->minimum,
					       exposure_max,
					       ov48b->exposure->step,
					       min_t(int, exposure_max,
						     mode->exposure_def));
		if (ret)
			return ret;
	}

	if (pm_runtime_get_if_in_use(dev) <= 0)
		return 0;

	switch (ctrl->id) {
	case V4L2_CID_EXPOSURE:
		cci_write(ov48b->regmap, OV48B_REG_EXPOSURE, ctrl->val, &ret);
		break;
	case V4L2_CID_ANALOGUE_GAIN:
		cci_write(ov48b->regmap, OV48B_REG_ANALOGUE_GAIN,
			  ctrl->val & 0x7ffe, &ret);
		break;
	case V4L2_CID_DIGITAL_GAIN:
		cci_write(ov48b->regmap, OV48B_REG_DIGITAL_GAIN,
			  ctrl->val << OV48B_DGTL_GAIN_SHIFT, &ret);
		break;
	case V4L2_CID_VBLANK:
		cci_write(ov48b->regmap, OV48B_REG_VTS,
			  format->height + ctrl->val, &ret);
		break;
	case V4L2_CID_HFLIP:
	case V4L2_CID_VFLIP:
		ret = ov48b_update_flip(ov48b, mode);
		break;
	case V4L2_CID_TEST_PATTERN:
		ret = ov48b_update_test_pattern(ov48b, mode, ctrl->val);
		break;
	case V4L2_CID_LINK_FREQ:
	case V4L2_CID_PIXEL_RATE:
	case V4L2_CID_HBLANK:
		/* Read-only, set by the mode */
		break;
	default:
		ret = -EINVAL;
		break;
	}

	pm_runtime_put_autosuspend(dev);

	return ret;
}

static const struct v4l2_ctrl_ops ov48b_ctrl_ops = {
	.s_ctrl = ov48b_set_ctrl,
};

static int ov48b_init_controls(struct ov48b *ov48b)
{
	const struct ov48b_mode *mode = &ov48b_modes[0];
	struct device *dev = ov48b->sd.dev;
	struct v4l2_fwnode_device_properties props;
	struct v4l2_ctrl_handler *hdl = &ov48b->ctrl_handler;
	u64 pixel_rate = ov48b_pixel_rate(mode);
	u32 llp = ov48b_llp(mode);
	int exposure_max;
	int ret;

	ret = v4l2_ctrl_handler_init(hdl, 13);
	if (ret)
		return ret;

	ov48b->link_freq =
		v4l2_ctrl_new_int_menu(hdl, &ov48b_ctrl_ops, V4L2_CID_LINK_FREQ,
				       ov48b->num_modes == ARRAY_SIZE(ov48b_modes) ?
				       OV48B_LINK_FREQ_730MHZ_IDX :
				       OV48B_LINK_FREQ_595MHZ_IDX,
				       mode->link_freq_idx,
				       ov48b_link_freq_menu);
	if (ov48b->link_freq)
		ov48b->link_freq->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	ov48b->pixel_rate = v4l2_ctrl_new_std(hdl, &ov48b_ctrl_ops,
					      V4L2_CID_PIXEL_RATE,
					      pixel_rate, pixel_rate, 1,
					      pixel_rate);

	ov48b->hblank = v4l2_ctrl_new_std(hdl, &ov48b_ctrl_ops,
					  V4L2_CID_HBLANK,
					  llp - mode->width, llp - mode->width,
					  1, llp - mode->width);
	if (ov48b->hblank)
		ov48b->hblank->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	ov48b->vblank = v4l2_ctrl_new_std(hdl, &ov48b_ctrl_ops,
					  V4L2_CID_VBLANK,
					  mode->vts_def - mode->height,
					  OV48B_VTS_MAX - mode->height, 1,
					  mode->vts_def - mode->height);

	exposure_max = mode->vts_def - OV48B_EXPOSURE_MARGIN;
	ov48b->exposure = v4l2_ctrl_new_std(hdl, &ov48b_ctrl_ops,
					    V4L2_CID_EXPOSURE,
					    OV48B_EXPOSURE_MIN, exposure_max,
					    OV48B_EXPOSURE_STEP,
					    min_t(int, exposure_max,
						  mode->exposure_def));

	v4l2_ctrl_new_std(hdl, &ov48b_ctrl_ops, V4L2_CID_ANALOGUE_GAIN,
			  OV48B_ANA_GAIN_MIN, OV48B_ANA_GAIN_MAX,
			  OV48B_ANA_GAIN_STEP, OV48B_ANA_GAIN_DEFAULT);

	v4l2_ctrl_new_std(hdl, &ov48b_ctrl_ops, V4L2_CID_DIGITAL_GAIN,
			  OV48B_DGTL_GAIN_MIN, OV48B_DGTL_GAIN_MAX,
			  OV48B_DGTL_GAIN_STEP, OV48B_DGTL_GAIN_DEFAULT);

	ov48b->hflip = v4l2_ctrl_new_std(hdl, &ov48b_ctrl_ops,
					 V4L2_CID_HFLIP, 0, 1, 1, 0);
	ov48b->vflip = v4l2_ctrl_new_std(hdl, &ov48b_ctrl_ops,
					 V4L2_CID_VFLIP, 0, 1, 1, 0);

	v4l2_ctrl_new_std_menu_items(hdl, &ov48b_ctrl_ops,
				     V4L2_CID_TEST_PATTERN,
				     ARRAY_SIZE(ov48b_test_pattern_menu) - 1,
				     0, 0, ov48b_test_pattern_menu);

	if (hdl->error) {
		ret = hdl->error;
		dev_err_probe(dev, ret, "control init failed\n");
		goto error;
	}

	ret = v4l2_fwnode_device_parse(dev, &props);
	if (ret)
		goto error;

	ret = v4l2_ctrl_new_fwnode_properties(hdl, &ov48b_ctrl_ops, &props);
	if (ret)
		goto error;

	ov48b->sd.ctrl_handler = hdl;

	return 0;

error:
	v4l2_ctrl_handler_free(hdl);

	return ret;
}

/* -----------------------------------------------------------------------------
 * Subdev operations
 */

static int ov48b_write_init(struct ov48b *ov48b)
{
	int ret;

	ret = cci_write(ov48b->regmap, OV48B_REG_SOFTWARE_RESET, 0x01, NULL);
	if (ret)
		return ret;

	usleep_range(5000, 6000);

	return cci_multi_reg_write(ov48b->regmap, ov48b_init_regs,
				   ARRAY_SIZE(ov48b_init_regs), NULL);
}

static int ov48b_enable_streams(struct v4l2_subdev *sd,
				struct v4l2_subdev_state *state, u32 pad,
				u64 streams_mask)
{
	struct ov48b *ov48b = to_ov48b(sd);
	struct device *dev = sd->dev;
	const struct v4l2_mbus_framefmt *format;
	const struct ov48b_mode *mode;
	int ret;

	format = v4l2_subdev_state_get_format(state, 0);
	mode = ov48b_find_mode(ov48b, format->width, format->height);

	ret = pm_runtime_resume_and_get(dev);
	if (ret < 0)
		return ret;

	if (!ov48b->init_done) {
		ret = ov48b_write_init(ov48b);
		if (ret) {
			dev_err(dev, "failed to write common registers\n");
			goto err_rpm_put;
		}
		ov48b->init_done = true;
	}

	ret = cci_multi_reg_write(ov48b->regmap, mode->reg_list.regs,
				  mode->reg_list.num_regs, NULL);
	if (ret) {
		dev_err(dev, "failed to write mode registers\n");
		goto err_rpm_put;
	}

	ret = __v4l2_ctrl_handler_setup(ov48b->sd.ctrl_handler);
	if (ret)
		goto err_rpm_put;

	ret = cci_write(ov48b->regmap, OV48B_REG_MODE_SELECT,
			OV48B_MODE_STREAMING, NULL);
	if (ret)
		goto err_rpm_put;

	/* Flips change the readout window and can't be changed while streaming */
	__v4l2_ctrl_grab(ov48b->vflip, true);
	__v4l2_ctrl_grab(ov48b->hflip, true);

	return 0;

err_rpm_put:
	pm_runtime_put_autosuspend(dev);
	return ret;
}

static int ov48b_disable_streams(struct v4l2_subdev *sd,
				 struct v4l2_subdev_state *state, u32 pad,
				 u64 streams_mask)
{
	struct ov48b *ov48b = to_ov48b(sd);
	struct device *dev = sd->dev;
	int ret;

	ret = cci_write(ov48b->regmap, OV48B_REG_MODE_SELECT,
			OV48B_MODE_STANDBY, NULL);
	if (ret)
		dev_err(dev, "failed to stop streaming\n");

	__v4l2_ctrl_grab(ov48b->vflip, false);
	__v4l2_ctrl_grab(ov48b->hflip, false);

	pm_runtime_put_autosuspend(dev);

	return ret;
}

static int ov48b_enum_mbus_code(struct v4l2_subdev *sd,
				struct v4l2_subdev_state *state,
				struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->index > 0)
		return -EINVAL;

	code->code = OV48B_MBUS_CODE;

	return 0;
}

static int ov48b_enum_frame_size(struct v4l2_subdev *sd,
				 struct v4l2_subdev_state *state,
				 struct v4l2_subdev_frame_size_enum *fse)
{
	struct ov48b *ov48b = to_ov48b(sd);

	if (fse->index >= ov48b->num_modes || fse->code != OV48B_MBUS_CODE)
		return -EINVAL;

	fse->min_width = ov48b_modes[fse->index].width;
	fse->max_width = fse->min_width;
	fse->min_height = ov48b_modes[fse->index].height;
	fse->max_height = fse->min_height;

	return 0;
}

static void ov48b_update_pad_format(const struct ov48b_mode *mode,
				    struct v4l2_mbus_framefmt *fmt)
{
	fmt->code = OV48B_MBUS_CODE;
	fmt->width = mode->width;
	fmt->height = mode->height;
	fmt->field = V4L2_FIELD_NONE;
	fmt->colorspace = V4L2_COLORSPACE_RAW;
	fmt->ycbcr_enc = V4L2_YCBCR_ENC_601;
	fmt->quantization = V4L2_QUANTIZATION_FULL_RANGE;
	fmt->xfer_func = V4L2_XFER_FUNC_NONE;
}

static int ov48b_update_controls(struct ov48b *ov48b,
				 const struct ov48b_mode *mode)
{
	u64 pixel_rate = ov48b_pixel_rate(mode);
	u32 hblank = ov48b_llp(mode) - mode->width;
	u32 vblank = mode->vts_def - mode->height;
	int exposure_max = mode->vts_def - OV48B_EXPOSURE_MARGIN;
	int ret;

	ret = __v4l2_ctrl_s_ctrl(ov48b->link_freq, mode->link_freq_idx);
	if (ret)
		return ret;

	ret = __v4l2_ctrl_modify_range(ov48b->pixel_rate, pixel_rate,
				       pixel_rate, 1, pixel_rate);
	if (ret)
		return ret;

	ret = __v4l2_ctrl_modify_range(ov48b->hblank, hblank, hblank, 1,
				       hblank);
	if (ret)
		return ret;

	ret = __v4l2_ctrl_modify_range(ov48b->vblank, vblank,
				       OV48B_VTS_MAX - mode->height, 1,
				       vblank);
	if (ret)
		return ret;

	ret = __v4l2_ctrl_s_ctrl(ov48b->vblank, vblank);
	if (ret)
		return ret;

	return __v4l2_ctrl_modify_range(ov48b->exposure,
					ov48b->exposure->minimum, exposure_max,
					ov48b->exposure->step,
					min_t(int, exposure_max,
					      mode->exposure_def));
}

static int ov48b_set_pad_format(struct v4l2_subdev *sd,
				struct v4l2_subdev_state *state,
				struct v4l2_subdev_format *fmt)
{
	struct ov48b *ov48b = to_ov48b(sd);
	const struct ov48b_mode *mode;
	struct v4l2_mbus_framefmt *format;
	struct v4l2_rect *crop;

	mode = v4l2_find_nearest_size(ov48b_modes, ov48b->num_modes,
				      width, height,
				      fmt->format.width, fmt->format.height);

	ov48b_update_pad_format(mode, &fmt->format);

	format = v4l2_subdev_state_get_format(state, 0);
	*format = fmt->format;

	crop = v4l2_subdev_state_get_crop(state, 0);
	*crop = mode->crop;

	if (fmt->which == V4L2_SUBDEV_FORMAT_ACTIVE)
		return ov48b_update_controls(ov48b, mode);

	return 0;
}

static int ov48b_get_selection(struct v4l2_subdev *sd,
			       struct v4l2_subdev_state *state,
			       struct v4l2_subdev_selection *sel)
{
	switch (sel->target) {
	case V4L2_SEL_TGT_CROP:
		sel->r = *v4l2_subdev_state_get_crop(state, 0);
		return 0;

	case V4L2_SEL_TGT_NATIVE_SIZE:
		sel->r.top = 0;
		sel->r.left = 0;
		sel->r.width = OV48B_NATIVE_WIDTH;
		sel->r.height = OV48B_NATIVE_HEIGHT;
		return 0;

	case V4L2_SEL_TGT_CROP_DEFAULT:
	case V4L2_SEL_TGT_CROP_BOUNDS:
		sel->r.top = OV48B_PIXEL_ARRAY_TOP;
		sel->r.left = OV48B_PIXEL_ARRAY_LEFT;
		sel->r.width = OV48B_PIXEL_ARRAY_WIDTH;
		sel->r.height = OV48B_PIXEL_ARRAY_HEIGHT;
		return 0;
	}

	return -EINVAL;
}

static int ov48b_init_state(struct v4l2_subdev *sd,
			    struct v4l2_subdev_state *state)
{
	struct v4l2_subdev_format fmt = {
		.which = V4L2_SUBDEV_FORMAT_TRY,
		.pad = 0,
		.format = {
			.code = OV48B_MBUS_CODE,
			.width = ov48b_modes[0].width,
			.height = ov48b_modes[0].height,
		},
	};

	return ov48b_set_pad_format(sd, state, &fmt);
}

static const struct v4l2_subdev_video_ops ov48b_video_ops = {
	.s_stream = v4l2_subdev_s_stream_helper,
};

static const struct v4l2_subdev_pad_ops ov48b_pad_ops = {
	.enum_mbus_code = ov48b_enum_mbus_code,
	.get_fmt = v4l2_subdev_get_fmt,
	.set_fmt = ov48b_set_pad_format,
	.get_selection = ov48b_get_selection,
	.enum_frame_size = ov48b_enum_frame_size,
	.enable_streams = ov48b_enable_streams,
	.disable_streams = ov48b_disable_streams,
};

static const struct v4l2_subdev_ops ov48b_subdev_ops = {
	.video = &ov48b_video_ops,
	.pad = &ov48b_pad_ops,
};

static const struct v4l2_subdev_internal_ops ov48b_internal_ops = {
	.init_state = ov48b_init_state,
};

/* -----------------------------------------------------------------------------
 * Power management
 */

static int ov48b_power_on(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct ov48b *ov48b = to_ov48b(sd);
	unsigned int i;
	int ret;

	gpiod_set_value_cansleep(ov48b->reset_gpio, 1);

	/* The supplies must be enabled in order: DOVDD, AVDD, DVDD */
	for (i = 0; i < OV48B_NUM_SUPPLIES; i++) {
		ret = regulator_enable(ov48b->supplies[i].consumer);
		if (ret) {
			dev_err(dev, "failed to enable %s supply: %d\n",
				ov48b->supplies[i].supply, ret);
			goto err_supplies;
		}
		usleep_range(1000, 1500);
	}

	if (ov48b->afvdd) {
		ret = regulator_enable(ov48b->afvdd);
		if (ret) {
			dev_err(dev, "failed to enable afvdd supply: %d\n",
				ret);
			goto err_supplies;
		}
	}

	gpiod_set_value_cansleep(ov48b->reset_gpio, 0);
	usleep_range(10000, 11000);

	ret = clk_prepare_enable(ov48b->xclk);
	if (ret) {
		dev_err(dev, "failed to enable clock: %d\n", ret);
		goto err_reset;
	}

	usleep_range(1000, 1500);

	ov48b->init_done = false;

	return 0;

err_reset:
	gpiod_set_value_cansleep(ov48b->reset_gpio, 1);
	if (ov48b->afvdd)
		regulator_disable(ov48b->afvdd);
err_supplies:
	while (i--)
		regulator_disable(ov48b->supplies[i].consumer);

	return ret;
}

static int ov48b_power_off(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct ov48b *ov48b = to_ov48b(sd);
	unsigned int i;

	clk_disable_unprepare(ov48b->xclk);
	usleep_range(1000, 1500);

	gpiod_set_value_cansleep(ov48b->reset_gpio, 1);
	usleep_range(1000, 1500);

	if (ov48b->afvdd)
		regulator_disable(ov48b->afvdd);

	for (i = OV48B_NUM_SUPPLIES; i-- > 0;) {
		regulator_disable(ov48b->supplies[i].consumer);
		if (i)
			usleep_range(1000, 1500);
	}

	return 0;
}

/* -----------------------------------------------------------------------------
 * Probe & remove
 */

static int ov48b_get_regulators(struct device *dev, struct ov48b *ov48b)
{
	unsigned int i;
	int ret;

	for (i = 0; i < OV48B_NUM_SUPPLIES; i++)
		ov48b->supplies[i].supply = ov48b_supply_names[i];

	ret = devm_regulator_bulk_get(dev, OV48B_NUM_SUPPLIES,
				      ov48b->supplies);
	if (ret)
		return dev_err_probe(dev, ret, "failed to get supplies\n");

	ov48b->afvdd = devm_regulator_get_optional(dev, "afvdd");
	if (IS_ERR(ov48b->afvdd)) {
		ret = PTR_ERR(ov48b->afvdd);
		if (ret != -ENODEV)
			return dev_err_probe(dev, ret,
					     "failed to get afvdd supply\n");
		ov48b->afvdd = NULL;
	}

	return 0;
}

static int ov48b_identify_module(struct ov48b *ov48b)
{
	struct device *dev = ov48b->sd.dev;
	u64 val;
	int ret;

	ret = cci_read(ov48b->regmap, OV48B_REG_CHIP_ID, &val, NULL);
	if (ret)
		return dev_err_probe(dev, ret, "failed to read chip id\n");

	if (val != OV48B_CHIP_ID)
		return dev_err_probe(dev, -ENODEV,
				     "chip id mismatch: %x != %llx\n",
				     OV48B_CHIP_ID, val);

	return 0;
}

static int ov48b_check_hwcfg(struct device *dev, struct ov48b *ov48b)
{
	struct v4l2_fwnode_endpoint ep_cfg = {
		.bus_type = V4L2_MBUS_CSI2_DPHY,
	};
	struct fwnode_handle *endpoint;
	unsigned long link_freq_bitmap;
	int ret;

	endpoint = fwnode_graph_get_next_endpoint(dev_fwnode(dev), NULL);
	if (!endpoint)
		return dev_err_probe(dev, -EINVAL, "endpoint node not found\n");

	ret = v4l2_fwnode_endpoint_alloc_parse(endpoint, &ep_cfg);
	fwnode_handle_put(endpoint);
	if (ret)
		return dev_err_probe(dev, ret, "could not parse endpoint\n");

	if (ep_cfg.bus.mipi_csi2.num_data_lanes != OV48B_NUM_LANES) {
		ret = dev_err_probe(dev, -EINVAL,
				    "only 4 data lanes are supported\n");
		goto out;
	}

	ret = v4l2_link_freq_to_bitmap(dev, ep_cfg.link_frequencies,
				       ep_cfg.nr_of_link_frequencies,
				       ov48b_link_freq_menu,
				       ARRAY_SIZE(ov48b_link_freq_menu),
				       &link_freq_bitmap);
	if (ret)
		goto out;

	if (!(link_freq_bitmap & BIT(OV48B_LINK_FREQ_595MHZ_IDX))) {
		ret = dev_err_probe(dev, -EINVAL,
				    "link frequency %lld Hz is required\n",
				    ov48b_link_freq_menu[OV48B_LINK_FREQ_595MHZ_IDX]);
		goto out;
	}

	ov48b->num_modes = ARRAY_SIZE(ov48b_modes);
	if (!(link_freq_bitmap & BIT(OV48B_LINK_FREQ_730MHZ_IDX)))
		ov48b->num_modes--;

out:
	v4l2_fwnode_endpoint_free(&ep_cfg);
	return ret;
}

static int ov48b_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct ov48b *ov48b;
	unsigned long freq;
	int ret;

	ov48b = devm_kzalloc(dev, sizeof(*ov48b), GFP_KERNEL);
	if (!ov48b)
		return -ENOMEM;

	v4l2_i2c_subdev_init(&ov48b->sd, client, &ov48b_subdev_ops);
	ov48b->sd.internal_ops = &ov48b_internal_ops;

	ret = ov48b_check_hwcfg(dev, ov48b);
	if (ret)
		return ret;

	ov48b->regmap = devm_cci_regmap_init_i2c(client, 16);
	if (IS_ERR(ov48b->regmap))
		return dev_err_probe(dev, PTR_ERR(ov48b->regmap),
				     "failed to initialize CCI\n");

	ov48b->xclk = devm_v4l2_sensor_clk_get(dev, NULL);
	if (IS_ERR(ov48b->xclk))
		return dev_err_probe(dev, PTR_ERR(ov48b->xclk),
				     "failed to get clock\n");

	freq = clk_get_rate(ov48b->xclk);
	if (freq != OV48B_XCLK_FREQ)
		return dev_err_probe(dev, -EINVAL,
				     "clock frequency %lu Hz not supported\n",
				     freq);

	ret = ov48b_get_regulators(dev, ov48b);
	if (ret)
		return ret;

	ov48b->reset_gpio = devm_gpiod_get_optional(dev, "reset",
						    GPIOD_OUT_HIGH);
	if (IS_ERR(ov48b->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(ov48b->reset_gpio),
				     "failed to get reset gpio\n");

	ret = ov48b_power_on(dev);
	if (ret)
		return ret;

	ret = ov48b_identify_module(ov48b);
	if (ret)
		goto error_power_off;

	ret = ov48b_init_controls(ov48b);
	if (ret)
		goto error_power_off;

	ov48b->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;
	ov48b->sd.entity.function = MEDIA_ENT_F_CAM_SENSOR;
	ov48b->pad.flags = MEDIA_PAD_FL_SOURCE;

	ret = media_entity_pads_init(&ov48b->sd.entity, 1, &ov48b->pad);
	if (ret) {
		dev_err_probe(dev, ret, "failed to init entity pads\n");
		goto error_handler_free;
	}

	ov48b->sd.state_lock = ov48b->ctrl_handler.lock;
	ret = v4l2_subdev_init_finalize(&ov48b->sd);
	if (ret) {
		dev_err_probe(dev, ret, "subdev init error\n");
		goto error_media_entity;
	}

	pm_runtime_set_active(dev);
	pm_runtime_enable(dev);

	ret = v4l2_async_register_subdev_sensor(&ov48b->sd);
	if (ret) {
		dev_err_probe(dev, ret, "failed to register sensor sub-device\n");
		goto error_subdev_cleanup;
	}

	pm_runtime_set_autosuspend_delay(dev, 1000);
	pm_runtime_use_autosuspend(dev);
	pm_runtime_idle(dev);

	return 0;

error_subdev_cleanup:
	v4l2_subdev_cleanup(&ov48b->sd);
	pm_runtime_disable(dev);
	pm_runtime_set_suspended(dev);

error_media_entity:
	media_entity_cleanup(&ov48b->sd.entity);

error_handler_free:
	v4l2_ctrl_handler_free(&ov48b->ctrl_handler);

error_power_off:
	ov48b_power_off(dev);

	return ret;
}

static void ov48b_remove(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	struct ov48b *ov48b = to_ov48b(sd);

	v4l2_async_unregister_subdev(sd);
	v4l2_subdev_cleanup(sd);
	media_entity_cleanup(&sd->entity);
	v4l2_ctrl_handler_free(&ov48b->ctrl_handler);

	pm_runtime_disable(&client->dev);
	if (!pm_runtime_status_suspended(&client->dev)) {
		ov48b_power_off(&client->dev);
		pm_runtime_set_suspended(&client->dev);
	}
}

static DEFINE_RUNTIME_DEV_PM_OPS(ov48b_pm_ops, ov48b_power_off,
				 ov48b_power_on, NULL);

static const struct of_device_id ov48b_of_match[] = {
	{ .compatible = "ovti,ov48b" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, ov48b_of_match);

static struct i2c_driver ov48b_i2c_driver = {
	.driver = {
		.name = "ov48b",
		.of_match_table = ov48b_of_match,
		.pm = pm_ptr(&ov48b_pm_ops),
	},
	.probe = ov48b_probe,
	.remove = ov48b_remove,
};
module_i2c_driver(ov48b_i2c_driver);

MODULE_DESCRIPTION("OmniVision OV48B image sensor driver");
MODULE_LICENSE("GPL");
