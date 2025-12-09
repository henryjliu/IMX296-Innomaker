/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * imx296.h - Sony IMX296 sensor driver header
 *
 * Copyright (c) 2024
 * Based on FRC971's driver and NVIDIA reference implementations
 *
 * Supports: Innomaker CAM-MIPI296RAW and similar IMX296-based cameras
 * Target: NVIDIA Jetson Orin Nano Super (JetPack 6.x / L4T R36.4)
 */

#ifndef __IMX296_H__
#define __IMX296_H__

#include <media/camera_common.h>

/* Sensor Dimensions */
#define IMX296_PIXEL_ARRAY_WIDTH    1456
#define IMX296_PIXEL_ARRAY_HEIGHT   1088

/* Active area (used for GStreamer) */
#define IMX296_ACTIVE_WIDTH         1440
#define IMX296_ACTIVE_HEIGHT        1080

/* Physical sensor size in mm */
#define IMX296_PHYSICAL_W           "4.968"
#define IMX296_PHYSICAL_H           "3.726"

/* Register size encoding macros */
#define IMX296_REG_8BIT(n)          ((1 << 16) | (n))
#define IMX296_REG_16BIT(n)         ((2 << 16) | (n))
#define IMX296_REG_24BIT(n)         ((3 << 16) | (n))
#define IMX296_REG_SIZE_SHIFT       16
#define IMX296_REG_ADDR_MASK        0xffff

/* Control Registers */
#define IMX296_CTRL00               IMX296_REG_8BIT(0x3000)
#define IMX296_CTRL00_STANDBY       BIT(0)
#define IMX296_CTRL08               IMX296_REG_8BIT(0x3008)
#define IMX296_CTRL08_REGHOLD       BIT(0)
#define IMX296_CTRL0A               IMX296_REG_8BIT(0x300a)
#define IMX296_CTRL0A_XMSTA         BIT(0)
#define IMX296_CTRL0B               IMX296_REG_8BIT(0x300b)
#define IMX296_CTRL0B_TRIGEN        BIT(0)
#define IMX296_CTRL0D               IMX296_REG_8BIT(0x300d)
#define IMX296_CTRL0D_WINMODE_ALL   (0 << 0)
#define IMX296_CTRL0E               IMX296_REG_8BIT(0x300e)
#define IMX296_CTRL0E_VREVERSE      BIT(0)
#define IMX296_CTRL0E_HREVERSE      BIT(1)

/* Timing Registers */
#define IMX296_VMAX                 IMX296_REG_24BIT(0x3010)
#define IMX296_HMAX                 IMX296_REG_16BIT(0x3014)

/* Temperature Sensor */
#define IMX296_TMDCTRL              IMX296_REG_8BIT(0x301d)
#define IMX296_TMDCTRL_LATCH        BIT(0)
#define IMX296_TMDOUT               IMX296_REG_16BIT(0x301e)
#define IMX296_TMDOUT_MASK          0x3ff

/* Black Level */
#define IMX296_BLKLEVELAUTO         IMX296_REG_8BIT(0x3022)
#define IMX296_BLKLEVELAUTO_ON      0x01
#define IMX296_BLKLEVELAUTO_OFF     0xf0

/* Sync */
#define IMX296_SYNCSEL              IMX296_REG_8BIT(0x3036)
#define IMX296_SYNCSEL_NORMAL       0xc0
#define IMX296_SYNCSEL_HIZ          0xf0

/* Clock Selection */
#define IMX296_INCKSEL(n)           IMX296_REG_8BIT(0x3089 + (n))

/* Exposure (Shutter) */
#define IMX296_SHS1                 IMX296_REG_24BIT(0x308d)

/* Sensor Info */
#define IMX296_SENSOR_INFO          IMX296_REG_16BIT(0x3148)
#define IMX296_SENSOR_INFO_MONO     BIT(15)
#define IMX296_SENSOR_INFO_IMX296LQ 0x4a00
#define IMX296_SENSOR_INFO_IMX296LL 0xca00

/* Gain Registers */
#define IMX296_GAINCTRL             IMX296_REG_8BIT(0x3200)
#define IMX296_GAIN                 IMX296_REG_16BIT(0x3204)
#define IMX296_GAIN_MIN             0
#define IMX296_GAIN_MAX             480
#define IMX296_GAINDLY              IMX296_REG_8BIT(0x3212)
#define IMX296_GAINDLY_NONE         0x08
#define IMX296_GAINDLY_1FRAME       0x09

/* Black Level */
#define IMX296_BLKLEVEL             IMX296_REG_16BIT(0x3254)

/* ROI */
#define IMX296_FID0_ROI             IMX296_REG_8BIT(0x3300)

/* MIPI */
#define IMX296_GTTABLENUM           IMX296_REG_8BIT(0x4114)
#define IMX296_MIPIC_AREA3W         IMX296_REG_16BIT(0x4182)
#define IMX296_CTRL418C             IMX296_REG_8BIT(0x418c)

/* Clock parameters for different input frequencies */
struct imx296_clk_params {
    unsigned int freq;
    u8 incksel[4];
    u8 ctrl418c;
};

/* Supported clock configurations - from Sony IMX296 datasheet */
static const struct imx296_clk_params imx296_clk_params[] = {
    { 37090910, { 0x80, 0x0b, 0x80, 0x08 }, 116 },
    { 37125000, { 0x80, 0x0b, 0x80, 0x08 }, 116 },
    { 54000000, { 0xb0, 0x0f, 0xb0, 0x0c }, 168 },
    { 74250000, { 0x80, 0x0f, 0x80, 0x0c }, 232 },
};

/* Sensor initialization sequence */
static const struct {
    unsigned int reg;
    unsigned int value;
} imx296_init_table[] = {
    { IMX296_REG_8BIT(0x3005), 0xf0 },
    { IMX296_REG_8BIT(0x309e), 0x04 },
    { IMX296_REG_8BIT(0x30a0), 0x04 },
    { IMX296_REG_8BIT(0x30a1), 0x3c },
    { IMX296_REG_8BIT(0x30a4), 0x5f },
    { IMX296_REG_8BIT(0x30a8), 0x91 },
    { IMX296_REG_8BIT(0x30ac), 0x28 },
    { IMX296_REG_8BIT(0x30af), 0x0b },
    { IMX296_REG_8BIT(0x30df), 0x00 },
    { IMX296_REG_8BIT(0x3165), 0x00 },
    { IMX296_REG_8BIT(0x3169), 0x10 },
    { IMX296_REG_8BIT(0x316a), 0x02 },
    { IMX296_REG_8BIT(0x31c8), 0xf3 },
    { IMX296_REG_8BIT(0x31d0), 0xf4 },
    { IMX296_REG_8BIT(0x321a), 0x00 },
    { IMX296_REG_8BIT(0x3226), 0x02 },
    { IMX296_REG_8BIT(0x3256), 0x01 },
    { IMX296_REG_8BIT(0x3541), 0x72 },
    { IMX296_REG_8BIT(0x3516), 0x77 },
    { IMX296_REG_8BIT(0x350b), 0x7f },
    { IMX296_REG_8BIT(0x3758), 0xa3 },
    { IMX296_REG_8BIT(0x3759), 0x00 },
    { IMX296_REG_8BIT(0x375a), 0x85 },
    { IMX296_REG_8BIT(0x375b), 0x00 },
    { IMX296_REG_8BIT(0x3832), 0xf5 },
    { IMX296_REG_8BIT(0x3833), 0x00 },
    { IMX296_REG_8BIT(0x38a2), 0xf6 },
    { IMX296_REG_8BIT(0x38a3), 0x00 },
    { IMX296_REG_8BIT(0x3a00), 0x80 },
    { IMX296_REG_8BIT(0x3d48), 0xa3 },
    { IMX296_REG_8BIT(0x3d49), 0x00 },
    { IMX296_REG_8BIT(0x3d4a), 0x85 },
    { IMX296_REG_8BIT(0x3d4b), 0x00 },
    { IMX296_REG_8BIT(0x400e), 0x58 },
    { IMX296_REG_8BIT(0x4014), 0x1c },
    { IMX296_REG_8BIT(0x4041), 0x2a },
    { IMX296_REG_8BIT(0x40a2), 0x06 },
    { IMX296_REG_8BIT(0x40c1), 0xf6 },
    { IMX296_REG_8BIT(0x40c7), 0x0f },
    { IMX296_REG_8BIT(0x40c8), 0x00 },
    { IMX296_REG_8BIT(0x4174), 0x00 },
};

/* Frame format definition */
static const int imx296_60fps[] = { 60 };

static const struct camera_common_frmfmt imx296_frmfmt[] = {
    {
        { IMX296_PIXEL_ARRAY_WIDTH, IMX296_PIXEL_ARRAY_HEIGHT },
        imx296_60fps,
        1,
        0,
        0
    },
};

#endif /* __IMX296_H__ */
