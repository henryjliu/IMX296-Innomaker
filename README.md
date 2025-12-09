# IMX296 Camera Driver for NVIDIA Jetson Orin Nano Super

Driver for Sony IMX296 global shutter cameras (Innomaker CAM-MIPI296RAW) on NVIDIA Jetson Orin Nano Super running JetPack 6.x (L4T R36.4).

## Status: DETECTED BUT NOT WORKING

The sensor is detected and the driver loads successfully, but **video capture does not work**. See [Known Issues](#known-issues) below for details.

## What Works

- Driver compiles and loads without errors
- I2C communication with sensor at address 0x1a works
- Sensor is properly identified as IMX296LQ (color) with temperature readout
- Device tree overlay applies successfully
- V4L2 subdevice is registered

**Example successful detection (dmesg):**
```
imx296 10-001a: probing IMX296 at 0x1a
imx296 10-001a: using clock-frequency from DT: 54000000 Hz
imx296 10-001a: matched clock params for 54000000 Hz
imx296 10-001a: IMX296LQ (color) detected (32.4C)
imx296 10-001a: IMX296 sensor driver loaded
```

## What Fails

When attempting to capture video with nvarguscamerasrc or v4l2-ctl, the stream fails to start.

**Symptoms:**
1. `nvarguscamerasrc` hangs or times out
2. `v4l2-ctl --stream-mmap` produces no frames or errors
3. NVCSI reports frame start/end but VI may not receive data properly

**Likely causes (needs investigation):**

1. **MIPI CSI-2 timing/clock configuration** - The IMX296 has specific clock requirements (54MHz input, 1-lane MIPI). The INCKSEL and timing registers may not be configured correctly for the Jetson's NVCSI receiver.

2. **Lane polarity/mapping** - The device tree specifies `lane_polarity = "6"` which may be incorrect for the Innomaker camera's physical wiring.

3. **Pixel clock mismatch** - The `pix_clk_hz` value (118.8 MHz) is calculated but may not match actual sensor output.

4. **CSI settle time** - `cil_settletime = "0"` may need tuning for reliable data reception.

5. **Missing MIPI initialization** - Some MIPI-related registers (0x40xx range) may need additional configuration for proper HS clock and data lane startup.

## Hardware

- **Camera**: Innomaker CAM-MIPI296RAW (Sony IMX296LQR color sensor)
- **Board**: NVIDIA Jetson Orin Nano Super Developer Kit
- **JetPack**: 6.0+ (L4T R36.2, R36.4)
- **Connection**: CAM0 port (J13 connector), 1-lane MIPI CSI-2

## Sensor Specifications

| Parameter      | Value                    |
|----------------|--------------------------|
| Sensor         | Sony IMX296LQR (Color)   |
| Resolution     | 1456 x 1088 (1.58 MP)    |
| Pixel Size     | 3.45 um                  |
| Shutter        | Global Shutter           |
| Max Frame Rate | 60 fps                   |
| Interface      | 1-lane MIPI CSI-2        |
| Output Format  | RAW10 Bayer              |
| I2C Address    | 0x1a                     |

## Building

### Prerequisites

```bash
sudo apt update
sudo apt install -y build-essential bc libssl-dev nvidia-l4t-kernel-headers device-tree-compiler
```

### Build

```bash
make all
```

### Install

```bash
sudo make install
```

Add to `/boot/extlinux/extlinux.conf`:
```
OVERLAYS /boot/tegra234-p3767-camera-imx296.dtbo
```

Reboot.

## Testing

Check I2C detection:
```bash
sudo i2cdetect -y -r 10
# Should show device at 0x1a
```

Check driver loaded:
```bash
dmesg | grep -i imx296
```

Attempt capture (currently fails):
```bash
gst-launch-1.0 nvarguscamerasrc sensor-id=0 ! \
    'video/x-raw(memory:NVMM),width=1456,height=1088,framerate=60/1' ! \
    nvvidconv ! xvimagesink
```

## Files

```
IMX296-Innomaker/
├── imx296.c                          # Main driver source
├── imx296.h                          # Register definitions
├── tegra234-p3767-camera-imx296.dts  # Device tree overlay
├── Makefile                          # Build system
└── README.md                         # This file
```

## Known Issues

### Issue 1: No Video Output
The main issue - sensor is detected but no frames are captured. The driver's start_streaming function executes without errors, but the NVCSI/VI pipeline doesn't receive valid data.

### Issue 2: Clock Configuration Uncertainty
The Innomaker camera has a 54MHz onboard crystal. The driver configures INCKSEL registers for 54MHz operation, but the exact values may need verification against Sony's datasheet or Innomaker's reference driver.

### Issue 3: Pixel Phase Unknown
The device tree uses `pixel_phase = "gbrg"` but the actual Bayer pattern of the IMX296LQR may be different (rggb, bggr, grbg).

## Debugging

Enable verbose kernel messages:
```bash
echo 8 > /proc/sys/kernel/printk
dmesg -w | grep -E "(imx296|nvcsi|vi|tegra)"
```

Check NVCSI status:
```bash
cat /sys/kernel/debug/tegra_nvcsi/status
```

## Contributing

This driver needs help! If you have:
- Sony IMX296 datasheet access
- Experience with NVIDIA tegracam drivers
- Working IMX296 driver for any platform to reference

Please open an issue or PR.

## References

- [FRC971 IMX296 Driver](https://github.com/AustinSchuh/971-Robot-Code) - Original reference
- [NVIDIA Camera Development Guide](https://docs.nvidia.com/jetson/archives/r36.4/DeveloperGuide/SD/CameraDevelopment/CameraSoftwareDevelopmentSolution.html)
- [Innomaker IMX296 Product Page](https://www.inno-maker.com/product/cam-mipi296/)

## License

GPL-2.0-only
