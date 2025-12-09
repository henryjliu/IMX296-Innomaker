// SPDX-License-Identifier: GPL-2.0-only
/*
 * imx296.c - Sony IMX296 sensor driver for NVIDIA Jetson
 *
 * Copyright (c) 2024
 * Based on FRC971's driver and NVIDIA tegracam framework
 *
 * Supports: Innomaker CAM-MIPI296RAW and similar IMX296-based cameras
 * Target: NVIDIA Jetson Orin Nano Super (JetPack 6.x / L4T R36.4)
 */

#define DEBUG 1

#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/gpio.h>
#include <linux/module.h>
#include <linux/seq_file.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/of_gpio.h>
#include <linux/version.h>

#include <media/tegra_v4l2_camera.h>
#include <media/tegracam_core.h>
#include <media/camera_common.h>

#include "imx296.h"

#define IMX296_DRIVER_NAME "imx296"
#define IMX296_HMAX_DEFAULT 1100

static const struct of_device_id imx296_of_match[] = {
	{ .compatible = "sony,imx296", },
	{ .compatible = "sony,imx296lq", },
	{ .compatible = "innomaker,imx296", },
	{ },
};
MODULE_DEVICE_TABLE(of, imx296_of_match);

static const u32 ctrl_cid_list[] = {
	TEGRA_CAMERA_CID_GAIN,
	TEGRA_CAMERA_CID_EXPOSURE,
	TEGRA_CAMERA_CID_FRAME_RATE,
	TEGRA_CAMERA_CID_SENSOR_MODE_ID,
};

struct imx296 {
	struct i2c_client		*i2c_client;
	struct v4l2_subdev		*subdev;
	struct camera_common_data	*s_data;
	struct tegracam_device		*tc_dev;

	u32				vmax;
	const struct imx296_clk_params	*clk_params;
};

static const struct regmap_config imx296_regmap_config = {
	.reg_bits = 16,
	.val_bits = 8,
	.cache_type = REGCACHE_NONE,
};

static int imx296_read(struct camera_common_data *s_data, u32 addr)
{
	u8 data[3] = { 0, 0, 0 };
	int ret;
	int bytes = (addr >> IMX296_REG_SIZE_SHIFT) & 3;

	ret = regmap_raw_read(s_data->regmap,
			      addr & IMX296_REG_ADDR_MASK, data, bytes);
	if (ret < 0) {
		dev_err(s_data->dev, "%s: read 0x%04x failed: %d\n",
			__func__, addr & IMX296_REG_ADDR_MASK, ret);
		return ret;
	}

	return (data[2] << 16) | (data[1] << 8) | data[0];
}

static int imx296_write(struct camera_common_data *s_data, u32 addr, u32 value,
			int *err)
{
	u8 data[3] = { value & 0xff, (value >> 8) & 0xff, value >> 16 };
	int ret;
	int bytes = (addr >> IMX296_REG_SIZE_SHIFT) & 3;

	if (err && *err)
		return *err;

	ret = regmap_raw_write(s_data->regmap, addr & IMX296_REG_ADDR_MASK,
			       data, bytes);
	if (ret < 0) {
		dev_err(s_data->dev, "%s: write 0x%04x = 0x%x failed: %d\n",
			__func__, addr & IMX296_REG_ADDR_MASK, value, ret);
		if (err)
			*err = ret;
	}

	return ret;
}

static unsigned int imx296_compute_vmax(const struct sensor_mode_properties *mode,
					u64 framerate)
{
	unsigned int vmax = min_t(u64,
		max_t(u64,
		      ((u64)(74250000ULL * (u64)mode->control_properties.framerate_factor) /
		       (framerate * IMX296_HMAX_DEFAULT)),
		      30 + IMX296_PIXEL_ARRAY_HEIGHT),
		1048575);

	return vmax;
}

static int imx296_set_group_hold(struct tegracam_device *tc_dev, bool val)
{
	struct camera_common_data *s_data = tc_dev->s_data;
	int err = 0;

	dev_dbg(tc_dev->dev, "%s: %s group_hold\n",
		__func__, val ? "enabling" : "disabling");

	imx296_write(s_data, IMX296_CTRL08,
		     val ? IMX296_CTRL08_REGHOLD : 0, &err);

	return err;
}

static int imx296_set_gain(struct tegracam_device *tc_dev, s64 val)
{
	struct camera_common_data *s_data = tc_dev->s_data;
	struct device *dev = tc_dev->dev;
	const struct sensor_mode_properties *mode =
		&s_data->sensor_props.sensor_modes[s_data->mode_prop_idx];
	int err = 0;
	s16 gain;

	if (val < mode->control_properties.min_gain_val)
		val = mode->control_properties.min_gain_val;
	else if (val > mode->control_properties.max_gain_val)
		val = mode->control_properties.max_gain_val;

	gain = (s16)val;

	if (gain < IMX296_GAIN_MIN)
		gain = IMX296_GAIN_MIN;
	else if (gain > IMX296_GAIN_MAX)
		gain = IMX296_GAIN_MAX;

	dev_dbg(dev, "%s: gain = %d\n", __func__, gain);

	imx296_write(s_data, IMX296_GAIN, gain, &err);

	return err;
}

static int imx296_set_frame_rate(struct tegracam_device *tc_dev, s64 val)
{
	struct camera_common_data *s_data = tc_dev->s_data;
	struct imx296 *priv = (struct imx296 *)tc_dev->priv;
	struct device *dev = tc_dev->dev;
	const struct sensor_mode_properties *mode =
		&s_data->sensor_props.sensor_modes[s_data->mode_prop_idx];
	int err = 0;
	unsigned int vmax;

	vmax = imx296_compute_vmax(mode, val);

	dev_dbg(dev, "%s: framerate = %lld, vmax = %u\n", __func__, val, vmax);

	imx296_write(s_data, IMX296_VMAX, vmax, &err);
	if (err == 0) {
		imx296_write(s_data, IMX296_HMAX, IMX296_HMAX_DEFAULT, &err);
		priv->vmax = vmax;
	}

	return err;
}

static int imx296_set_exposure(struct tegracam_device *tc_dev, s64 val)
{
	struct camera_common_data *s_data = tc_dev->s_data;
	struct imx296 *priv = (struct imx296 *)tc_dev->priv;
	int err = 0;
	s64 new_val;
	u32 shs1;

	new_val = min_t(s64, val, (s64)(priv->vmax - 4));
	shs1 = priv->vmax - new_val;

	dev_dbg(s_data->dev, "%s: exposure = %lld, shs1 = %u, vmax = %u\n",
		__func__, val, shs1, priv->vmax);

	imx296_write(s_data, IMX296_SHS1, shs1, &err);

	return err;
}

static struct tegracam_ctrl_ops imx296_ctrl_ops = {
	.numctrls = ARRAY_SIZE(ctrl_cid_list),
	.ctrl_cid_list = ctrl_cid_list,
	.set_gain = imx296_set_gain,
	.set_exposure = imx296_set_exposure,
	.set_frame_rate = imx296_set_frame_rate,
	.set_group_hold = imx296_set_group_hold,
};

static int imx296_power_on(struct camera_common_data *s_data)
{
	int err = 0;
	struct camera_common_power_rail *pw = s_data->power;
	struct camera_common_pdata *pdata = s_data->pdata;
	struct device *dev = s_data->dev;

	dev_dbg(dev, "%s: power on\n", __func__);

	if (pdata && pdata->power_on) {
		err = pdata->power_on(pw);
		if (err) {
			dev_err(dev, "%s: power on failed\n", __func__);
		} else {
			pw->state = SWITCH_ON;
		}
		return err;
	}

	if (pw->mclk) {
		err = camera_common_mclk_enable(s_data);
		if (err)
			dev_dbg(dev, "%s: mclk enable failed\n", __func__);
	} else {
		dev_dbg(dev, "%s: no mclk, using onboard crystal\n", __func__);
	}

	if (gpio_is_valid(pw->reset_gpio)) {
		gpio_set_value_cansleep(pw->reset_gpio, 0);
	}

	usleep_range(15, 20);

	if (pw->avdd) {
		err = regulator_enable(pw->avdd);
		if (err)
			goto avdd_fail;
	}

	if (pw->iovdd) {
		err = regulator_enable(pw->iovdd);
		if (err)
			goto iovdd_fail;
	}

	if (pw->dvdd) {
		err = regulator_enable(pw->dvdd);
		if (err)
			goto dvdd_fail;
	}

	usleep_range(5000, 5100);

	if (gpio_is_valid(pw->reset_gpio)) {
		gpio_set_value_cansleep(pw->reset_gpio, 1);
	}

	usleep_range(300000, 310000);

	pw->state = SWITCH_ON;
	return 0;

dvdd_fail:
	if (pw->iovdd)
		regulator_disable(pw->iovdd);
iovdd_fail:
	if (pw->avdd)
		regulator_disable(pw->avdd);
avdd_fail:
	dev_err(dev, "%s: power on failed\n", __func__);
	return err;
}

static int imx296_power_off(struct camera_common_data *s_data)
{
	struct camera_common_power_rail *pw = s_data->power;
	struct camera_common_pdata *pdata = s_data->pdata;
	struct device *dev = s_data->dev;
	int err = 0;

	dev_dbg(dev, "%s: power off\n", __func__);

	if (pdata && pdata->power_off) {
		err = pdata->power_off(pw);
		if (err)
			dev_err(dev, "%s: power off failed\n", __func__);
		pw->state = SWITCH_OFF;
		return err;
	}

	if (gpio_is_valid(pw->reset_gpio))
		gpio_set_value_cansleep(pw->reset_gpio, 0);

	usleep_range(15, 20);

	if (pw->dvdd)
		regulator_disable(pw->dvdd);
	if (pw->iovdd)
		regulator_disable(pw->iovdd);
	if (pw->avdd)
		regulator_disable(pw->avdd);

	if (pw->mclk)
		camera_common_mclk_disable(s_data);

	pw->state = SWITCH_OFF;
	return 0;
}

static int imx296_power_get(struct tegracam_device *tc_dev)
{
	struct device *dev = tc_dev->dev;
	struct camera_common_data *s_data = tc_dev->s_data;
	struct camera_common_power_rail *pw = s_data->power;
	struct camera_common_pdata *pdata = s_data->pdata;
	const char *mclk_name;
	struct clk *parent;
	int err = 0;

	if (!pdata) {
		dev_err(dev, "pdata missing\n");
		return -EFAULT;
	}

	/* MCLK is optional - camera may have onboard crystal */
	mclk_name = pdata->mclk_name ? pdata->mclk_name : "cam_mclk1";
	pw->mclk = devm_clk_get(dev, mclk_name);
	if (IS_ERR(pw->mclk)) {
		dev_info(dev, "mclk not available, camera using onboard crystal\n");
		pw->mclk = NULL;
	} else if (pdata->parentclk_name) {
		parent = devm_clk_get(dev, pdata->parentclk_name);
		if (!IS_ERR(parent))
			clk_set_parent(pw->mclk, parent);
	}

	if (pdata->regulators.avdd)
		err |= camera_common_regulator_get(dev, &pw->avdd,
						   pdata->regulators.avdd);
	if (pdata->regulators.iovdd)
		err |= camera_common_regulator_get(dev, &pw->iovdd,
						   pdata->regulators.iovdd);
	if (pdata->regulators.dvdd)
		err |= camera_common_regulator_get(dev, &pw->dvdd,
						   pdata->regulators.dvdd);
	if (err) {
		dev_dbg(dev, "%s: regulators not configured\n", __func__);
		err = 0;
	}

	pw->reset_gpio = pdata->reset_gpio;
	if (gpio_is_valid(pw->reset_gpio)) {
		err = gpio_request(pw->reset_gpio, "cam_reset_gpio");
		if (err < 0) {
			dev_err(dev, "%s: unable to request reset_gpio (%d)\n",
				__func__, err);
			goto done;
		}
		err = gpio_direction_output(pw->reset_gpio, 0);
		if (err < 0) {
			dev_err(dev, "%s: unable to set reset_gpio direction (%d)\n",
				__func__, err);
			gpio_free(pw->reset_gpio);
			goto done;
		}
	}

done:
	pw->state = SWITCH_OFF;
	return err;
}

static int imx296_power_put(struct tegracam_device *tc_dev)
{
	struct camera_common_data *s_data = tc_dev->s_data;
	struct camera_common_power_rail *pw = s_data->power;

	if (unlikely(!pw))
		return -EFAULT;

	if (likely(pw->dvdd))
		devm_regulator_put(pw->dvdd);
	if (likely(pw->avdd))
		devm_regulator_put(pw->avdd);
	if (likely(pw->iovdd))
		devm_regulator_put(pw->iovdd);

	pw->dvdd = NULL;
	pw->avdd = NULL;
	pw->iovdd = NULL;

	if (gpio_is_valid(pw->reset_gpio))
		gpio_free(pw->reset_gpio);

	return 0;
}

static struct camera_common_pdata *imx296_parse_dt(struct tegracam_device *tc_dev)
{
	struct device *dev = tc_dev->dev;
	struct device_node *np = dev->of_node;
	struct camera_common_pdata *board_priv_pdata;
	const struct of_device_id *match;
	int gpio;
	int err;

	if (!np)
		return NULL;

	match = of_match_device(imx296_of_match, dev);
	if (!match) {
		dev_err(dev, "Failed to find matching dt id\n");
		return NULL;
	}

	board_priv_pdata = devm_kzalloc(dev, sizeof(*board_priv_pdata),
					GFP_KERNEL);
	if (!board_priv_pdata)
		return NULL;

	err = of_property_read_string(np, "mclk", &board_priv_pdata->mclk_name);
	if (err)
		dev_dbg(dev, "mclk not in DT, using default\n");

	gpio = of_get_named_gpio(np, "reset-gpios", 0);
	if (gpio < 0) {
		if (gpio == -EPROBE_DEFER)
			return ERR_PTR(-EPROBE_DEFER);
		dev_dbg(dev, "reset-gpios not found\n");
		gpio = -1;
	}
	board_priv_pdata->reset_gpio = gpio;

	of_property_read_string(np, "avdd-reg", &board_priv_pdata->regulators.avdd);
	of_property_read_string(np, "iovdd-reg", &board_priv_pdata->regulators.iovdd);
	of_property_read_string(np, "dvdd-reg", &board_priv_pdata->regulators.dvdd);

	board_priv_pdata->has_eeprom = of_property_read_bool(np, "has-eeprom");

	return board_priv_pdata;
}

static int imx296_set_mode(struct tegracam_device *tc_dev)
{
	struct imx296 *priv = (struct imx296 *)tegracam_get_privdata(tc_dev);
	struct camera_common_data *s_data = tc_dev->s_data;
	int err = 0;
	int i;

	dev_dbg(tc_dev->dev, "%s: mode = %d\n", __func__, s_data->mode);

	if (s_data->mode != 0) {
		dev_err(tc_dev->dev, "%s: invalid mode %d\n",
			__func__, s_data->mode);
		return -EINVAL;
	}

	for (i = 0; i < ARRAY_SIZE(imx296_init_table); i++) {
		imx296_write(s_data, imx296_init_table[i].reg,
			     imx296_init_table[i].value, &err);
		if (err)
			return err;
	}

	imx296_write(s_data, IMX296_FID0_ROI, 0, &err);
	imx296_write(s_data, IMX296_MIPIC_AREA3W, IMX296_PIXEL_ARRAY_HEIGHT, &err);
	imx296_write(s_data, IMX296_CTRL0D, 0, &err);
	imx296_write(s_data, IMX296_HMAX, IMX296_HMAX_DEFAULT, &err);
	imx296_write(s_data, IMX296_VMAX, priv->vmax, &err);

	if (priv->clk_params) {
		for (i = 0; i < 4; i++) {
			imx296_write(s_data, IMX296_INCKSEL(i),
				     priv->clk_params->incksel[i], &err);
		}
		imx296_write(s_data, IMX296_GTTABLENUM, 0xc5, &err);
		imx296_write(s_data, IMX296_CTRL418C,
			     priv->clk_params->ctrl418c, &err);
	}

	imx296_write(s_data, IMX296_GAINDLY, IMX296_GAINDLY_1FRAME, &err);
	imx296_write(s_data, IMX296_BLKLEVEL, 0x03c, &err);

	return err;
}

static int imx296_start_streaming(struct tegracam_device *tc_dev)
{
	struct camera_common_data *s_data = tc_dev->s_data;
	int err = 0;
	int reg_val;

	dev_info(tc_dev->dev, "%s: starting stream\n", __func__);

	imx296_write(s_data, IMX296_CTRL00, 0, &err);
	usleep_range(2000, 5000);

	reg_val = imx296_read(s_data, IMX296_CTRL00);
	dev_info(tc_dev->dev, "%s: CTRL00 (standby) = 0x%02x (expect 0)\n",
		 __func__, reg_val);

	imx296_write(s_data, IMX296_CTRL0B, 0, &err);
	reg_val = imx296_read(s_data, IMX296_CTRL0B);
	dev_info(tc_dev->dev, "%s: CTRL0B (trigger) = 0x%02x (expect 0)\n",
		 __func__, reg_val);

	imx296_write(s_data, IMX296_REG_8BIT(0x4101), 0x04, &err);

	imx296_write(s_data, IMX296_CTRL0A, 0, &err);
	reg_val = imx296_read(s_data, IMX296_CTRL0A);
	dev_info(tc_dev->dev, "%s: CTRL0A (xmsta) = 0x%02x (expect 0)\n",
		 __func__, reg_val);

	reg_val = imx296_read(s_data, IMX296_INCKSEL(0));
	dev_info(tc_dev->dev, "%s: INCKSEL0 = 0x%02x\n", __func__, reg_val);

	reg_val = imx296_read(s_data, IMX296_HMAX);
	dev_info(tc_dev->dev, "%s: HMAX = %d\n", __func__, reg_val);

	reg_val = imx296_read(s_data, IMX296_VMAX);
	dev_info(tc_dev->dev, "%s: VMAX = %d\n", __func__, reg_val);

	reg_val = imx296_read(s_data, IMX296_CTRL418C);
	dev_info(tc_dev->dev, "%s: CTRL418C = %d\n", __func__, reg_val);

	reg_val = imx296_read(s_data, IMX296_MIPIC_AREA3W);
	dev_info(tc_dev->dev, "%s: MIPIC_AREA3W = %d\n", __func__, reg_val);

	reg_val = imx296_read(s_data, IMX296_REG_8BIT(0x40dc));
	dev_info(tc_dev->dev, "%s: HSST (0x40dc) = 0x%02x\n", __func__, reg_val);

	reg_val = imx296_read(s_data, IMX296_REG_8BIT(0x4101));
	dev_info(tc_dev->dev, "%s: CKREQSEL (0x4101) = 0x%02x\n", __func__, reg_val);

	reg_val = imx296_read(s_data, IMX296_GTTABLENUM);
	dev_info(tc_dev->dev, "%s: GTTABLENUM (0x4114) = 0x%02x\n", __func__, reg_val);

	dev_info(tc_dev->dev, "%s: stream started, err=%d\n", __func__, err);
	return err;
}

static int imx296_stop_streaming(struct tegracam_device *tc_dev)
{
	struct camera_common_data *s_data = tc_dev->s_data;
	int err = 0;

	dev_dbg(tc_dev->dev, "%s\n", __func__);

	imx296_write(s_data, IMX296_CTRL0A, IMX296_CTRL0A_XMSTA, &err);
	imx296_write(s_data, IMX296_CTRL00, IMX296_CTRL00_STANDBY, &err);

	return err;
}

static int imx296_write_reg(struct camera_common_data *s_data, u16 addr, u8 val)
{
	return imx296_write(s_data, IMX296_REG_8BIT(addr), val, NULL);
}

static int imx296_read_reg(struct camera_common_data *s_data, u16 addr, u8 *val)
{
	int ret = imx296_read(s_data, IMX296_REG_8BIT(addr));
	if (ret < 0)
		return ret;
	*val = ret & 0xff;
	return 0;
}

static struct camera_common_sensor_ops imx296_common_ops = {
	.numfrmfmts = ARRAY_SIZE(imx296_frmfmt),
	.frmfmt_table = imx296_frmfmt,
	.power_on = imx296_power_on,
	.power_off = imx296_power_off,
	.write_reg = imx296_write_reg,
	.read_reg = imx296_read_reg,
	.parse_dt = imx296_parse_dt,
	.power_get = imx296_power_get,
	.power_put = imx296_power_put,
	.set_mode = imx296_set_mode,
	.start_streaming = imx296_start_streaming,
	.stop_streaming = imx296_stop_streaming,
};

static int imx296_read_temperature(struct imx296 *priv, int *temp)
{
	int tmdout;
	int ret;

	ret = imx296_write(priv->s_data, IMX296_TMDCTRL,
			   IMX296_TMDCTRL_LATCH, NULL);
	if (ret < 0)
		return ret;

	tmdout = imx296_read(priv->s_data, IMX296_TMDOUT);
	if (tmdout < 0)
		return tmdout;

	tmdout &= IMX296_TMDOUT_MASK;

	/* T(C) = 246.312 - 0.304 * TMDOUT */
	*temp = 246312 - 304 * tmdout;

	return imx296_write(priv->s_data, IMX296_TMDCTRL, 0, NULL);
}

static int imx296_identify_sensor(struct imx296 *priv)
{
	struct device *dev = priv->tc_dev->dev;
	int ret;
	int temp = 0;
	unsigned int model;
	unsigned int sensor_info;

	ret = imx296_write(priv->s_data, IMX296_CTRL00, 0, NULL);
	if (ret < 0) {
		dev_err(dev, "failed to wake sensor: %d\n", ret);
		return ret;
	}

	usleep_range(2000, 5000);

	ret = imx296_read(priv->s_data, IMX296_SENSOR_INFO);
	if (ret < 0) {
		dev_err(dev, "failed to read sensor info: %d\n", ret);
		goto done;
	}

	sensor_info = ret;
	model = (sensor_info >> 6) & 0x1ff;

	if (model != 296) {
		dev_err(dev, "unknown sensor model: %u (reg=0x%04x)\n",
			model, ret);
		ret = -ENODEV;
		goto done;
	}

	ret = imx296_read_temperature(priv, &temp);
	if (ret < 0)
		goto done;

	dev_info(dev, "IMX296%s detected (%d.%dC)\n",
		 (sensor_info & IMX296_SENSOR_INFO_MONO) ? "LL (mono)" : "LQ (color)",
		 temp / 1000, (temp / 100) % 10);

	ret = 0;

done:
	imx296_write(priv->s_data, IMX296_CTRL00, IMX296_CTRL00_STANDBY, NULL);
	return ret;
}

static int imx296_board_setup(struct imx296 *priv)
{
	struct camera_common_data *s_data = priv->s_data;
	struct camera_common_power_rail *pw = s_data->power;
	struct device *dev = s_data->dev;
	int err;

	dev_dbg(dev, "%s\n", __func__);

	if (pw->mclk) {
		err = camera_common_mclk_enable(s_data);
		if (err)
			dev_dbg(dev, "mclk enable failed\n");
	}

	err = imx296_power_on(s_data);
	if (err) {
		dev_err(dev, "failed to power on: %d\n", err);
		if (pw->mclk)
			camera_common_mclk_disable(s_data);
		return err;
	}

	err = imx296_identify_sensor(priv);

	imx296_power_off(s_data);
	if (pw->mclk)
		camera_common_mclk_disable(s_data);
	return err;
}

static int imx296_open(struct v4l2_subdev *sd, struct v4l2_subdev_fh *fh)
{
	struct i2c_client *client = v4l2_get_subdevdata(sd);

	dev_dbg(&client->dev, "%s\n", __func__);
	return 0;
}

static const struct v4l2_subdev_internal_ops imx296_subdev_internal_ops = {
	.open = imx296_open,
};

static int imx296_probe(struct i2c_client *client,
			const struct i2c_device_id *id)
{
	struct device *dev = &client->dev;
	struct tegracam_device *tc_dev;
	struct imx296 *priv;
	unsigned long clk_rate;
	int i;
	int err;

	dev_info(dev, "probing IMX296 at 0x%02x\n", client->addr);

	if (!IS_ENABLED(CONFIG_OF) || !client->dev.of_node)
		return -EINVAL;

	priv = devm_kzalloc(dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	tc_dev = devm_kzalloc(dev, sizeof(*tc_dev), GFP_KERNEL);
	if (!tc_dev)
		return -ENOMEM;

	priv->i2c_client = tc_dev->client = client;
	tc_dev->dev = dev;
	strncpy(tc_dev->name, IMX296_DRIVER_NAME, sizeof(tc_dev->name));
	tc_dev->dev_regmap_config = &imx296_regmap_config;
	tc_dev->sensor_ops = &imx296_common_ops;
	tc_dev->v4l2sd_internal_ops = &imx296_subdev_internal_ops;
	tc_dev->tcctrl_ops = &imx296_ctrl_ops;

	err = tegracam_device_register(tc_dev);
	if (err) {
		dev_err(dev, "tegracam registration failed: %d\n", err);
		return err;
	}

	priv->tc_dev = tc_dev;
	priv->s_data = tc_dev->s_data;
	priv->subdev = &tc_dev->s_data->subdev;
	tegracam_set_privdata(tc_dev, priv);

	{
		u32 clk_freq;
		if (of_property_read_u32(dev->of_node, "clock-frequency", &clk_freq) == 0) {
			clk_rate = clk_freq;
			dev_info(dev, "using clock-frequency from DT: %lu Hz\n", clk_rate);
		} else {
			clk_rate = clk_get_rate(priv->s_data->power->mclk);
			dev_info(dev, "using clock rate from clk framework: %lu Hz\n", clk_rate);
		}
	}

	for (i = 0; i < ARRAY_SIZE(imx296_clk_params); i++) {
		if (clk_rate == imx296_clk_params[i].freq) {
			priv->clk_params = &imx296_clk_params[i];
			dev_info(dev, "matched clock params for %lu Hz\n", clk_rate);
			break;
		}
	}

	if (!priv->clk_params) {
		dev_warn(dev, "clock rate %lu not in table, using 54MHz default\n",
			 clk_rate);
		priv->clk_params = &imx296_clk_params[2];
	}

	err = imx296_board_setup(priv);
	if (err) {
		dev_err(dev, "board setup failed: %d\n", err);
		tegracam_device_unregister(tc_dev);
		return err;
	}

	err = tegracam_v4l2subdev_register(tc_dev, true);
	if (err) {
		dev_err(dev, "v4l2 subdev registration failed: %d\n", err);
		tegracam_device_unregister(tc_dev);
		return err;
	}

	{
		const struct sensor_mode_properties *mode =
			&priv->s_data->sensor_props.sensor_modes[
				priv->s_data->mode_prop_idx];
		priv->vmax = imx296_compute_vmax(mode,
			mode->control_properties.max_framerate);
	}

	dev_info(dev, "IMX296 sensor driver loaded\n");
	return 0;
}

static int imx296_remove(struct i2c_client *client)
{
	struct camera_common_data *s_data = to_camera_common_data(&client->dev);
	struct imx296 *priv = (struct imx296 *)s_data->priv;

	tegracam_v4l2subdev_unregister(priv->tc_dev);
	tegracam_device_unregister(priv->tc_dev);

	dev_info(&client->dev, "IMX296 sensor driver removed\n");
	return 0;
}

static const struct i2c_device_id imx296_id[] = {
	{ IMX296_DRIVER_NAME, 0 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, imx296_id);

static struct i2c_driver imx296_i2c_driver = {
	.driver = {
		.name = IMX296_DRIVER_NAME,
		.owner = THIS_MODULE,
		.of_match_table = of_match_ptr(imx296_of_match),
	},
	.probe = imx296_probe,
	.remove = imx296_remove,
	.id_table = imx296_id,
};

module_i2c_driver(imx296_i2c_driver);

MODULE_DESCRIPTION("Sony IMX296 sensor driver for NVIDIA Jetson");
MODULE_AUTHOR("Based on FRC971 and NVIDIA reference implementations");
MODULE_LICENSE("GPL v2");
