# IMX296 Camera Driver for NVIDIA Jetson Orin Nano Super

Driver for Sony IMX296 global shutter cameras (Innomaker CAM-MIPI296RAW) on NVIDIA Jetson Orin Nano Super running JetPack 6.x (L4T R36.4).

## Status: DETECTED BUT NOT WORKING

The sensor is detected and the driver loads successfully, but **video capture does not work**. See [Known Issues](#known-issues) below for details.

## What Works

- Driver compiles and loads without errors
- I2C communication with sensor at address 0x1a works
- Sensor is properly identified as IMX296LL (mono) with temperature readout
- Device tree overlay applies successfully
- V4L2 subdevice is registered
- All sensor registers read back correctly after streaming starts

**Example successful detection (dmesg):**
```
imx296 2-001a: probing IMX296 at 0x1a
imx296 2-001a: using clock-frequency from DT: 37125000 Hz
imx296 2-001a: matched clock params for 37125000 Hz
imx296 2-001a: IMX296LL (mono) detected (39.2C)
imx296 2-001a: IMX296 sensor driver loaded
```

## What Fails

When attempting to capture video with nvarguscamerasrc or v4l2-ctl, the stream times out:

```
tegra-camrtc-capture-vi tegra-capture-vi: uncorr_err: request timed out after 2500 ms
```

**Symptoms:**
1. `nvarguscamerasrc` hangs or times out
2. `v4l2-ctl --stream-mmap` produces timeout errors
3. No NVCSI trace events captured - MIPI data not arriving at receiver

**What was tried:**

1. **Clock frequencies**: 54MHz (Jetson can't output), 37.125MHz (Jetson outputs 37.09MHz)
2. **Lane polarity**: 0, 2, 6 - none worked
3. **CSI port**: port-index 0 and 1, serial_a and serial_b
4. **MCLK**: With Jetson clock, without (assuming onboard crystal)

**Root cause hypothesis:**

The Innomaker camera likely requires exactly 54MHz external clock, but the Jetson Orin Nano's clock generator cannot output 54MHz (pllp_out0=408MHz, closest divisor gives 51MHz). Using 37.09MHz with matching INCKSEL params doesn't produce valid MIPI output - possibly the IMX296 PLL doesn't lock properly at this frequency despite being documented as supported.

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

## Quick Start

### 1. Install Dependencies

```bash
sudo apt update
sudo apt install -y build-essential bc libssl-dev device-tree-compiler

# Install kernel headers (required for module compilation)
sudo apt install -y nvidia-l4t-kernel-headers

# Verify NVIDIA out-of-tree modules are present
ls /usr/src/nvidia/nvidia-oot/include/media/
# Should show: camera_common.h, tegracam_core.h, etc.
```

### 2. Clone and Build

```bash
git clone https://github.com/henryjliu/IMX296-Innomaker.git
cd IMX296-Innomaker

# Build kernel module and device tree overlay
make all
```

**Expected output:**
```
make -C /lib/modules/5.15.148-tegra/build M=/home/user/IMX296-Innomaker ...
  CC [M]  /home/user/IMX296-Innomaker/imx296.o
  ...
  LD [M]  /home/user/IMX296-Innomaker/imx296.ko
dtc -@ -I dts -O dtb -o tegra234-p3767-camera-imx296.dtbo ...
```

### 3. Install

```bash
# Install kernel module
sudo make install

# Or manually:
sudo cp imx296.ko /lib/modules/$(uname -r)/extra/
sudo depmod -a
sudo cp tegra234-p3767-camera-imx296.dtbo /boot/
```

### 4. Enable Device Tree Overlay

Edit `/boot/extlinux/extlinux.conf` and add the OVERLAYS line:

```
LABEL primary
    MENU LABEL primary kernel
    LINUX /boot/Image
    INITRD /boot/initrd
    APPEND ${cbootargs} root=/dev/mmcblk0p1 rw rootwait
    OVERLAYS /boot/tegra234-p3767-camera-imx296.dtbo
```

### 5. Connect Camera and Reboot

1. Power off the Jetson
2. Connect camera to **CAM0** port (J13 connector on carrier board)
3. Power on and boot

## Testing

### Verify I2C Detection

```bash
# Camera should appear at address 0x1a on I2C bus 10
sudo i2cdetect -y -r 10
```

**Expected output:**
```
     0  1  2  3  4  5  6  7  8  9  a  b  c  d  e  f
00:          -- -- -- -- -- -- -- -- -- -- -- -- --
10: -- -- -- -- -- -- -- -- -- -- 1a -- -- -- -- --
...
```

### Verify Driver Loaded

```bash
# Check kernel messages
dmesg | grep -i imx296

# Check module is loaded
lsmod | grep imx296
```

**Expected dmesg output:**
```
imx296 10-001a: probing IMX296 at 0x1a
imx296 10-001a: using clock-frequency from DT: 54000000 Hz
imx296 10-001a: matched clock params for 54000000 Hz
imx296 10-001a: IMX296LQ (color) detected (32.4C)
imx296 10-001a: IMX296 sensor driver loaded
```

### Check V4L2 Device

```bash
# List video devices
v4l2-ctl --list-devices

# Check sensor info
v4l2-ctl -d /dev/video0 --all
```

### Attempt Video Capture (Currently Fails)

```bash
# Using NVIDIA argus (hangs/times out)
gst-launch-1.0 nvarguscamerasrc sensor-id=0 ! \
    'video/x-raw(memory:NVMM),width=1456,height=1088,framerate=30/1' ! \
    nvvidconv ! xvimagesink

# Using v4l2 directly
v4l2-ctl -d /dev/video0 --set-fmt-video=width=1456,height=1088,pixelformat=RG10 \
    --stream-mmap --stream-count=10

# Save raw frames
v4l2-ctl -d /dev/video0 --set-fmt-video=width=1456,height=1088,pixelformat=RG10 \
    --stream-mmap --stream-to=frame.raw --stream-count=1
```

### Manual Module Load/Unload (for testing)

```bash
# Unload
sudo rmmod imx296

# Load with debug
sudo insmod imx296.ko
dmesg | tail -20
```

## Debugging

### Enable Verbose Kernel Messages

```bash
# Set kernel log level to debug
echo 8 | sudo tee /proc/sys/kernel/printk

# Watch live kernel messages
sudo dmesg -w | grep -E "(imx296|nvcsi|vi|tegra|camera)"
```

### Check NVCSI/VI Status

```bash
# NVCSI debug info
sudo cat /sys/kernel/debug/tegra_nvcsi/status

# VI debug info
sudo cat /sys/kernel/debug/tegra_vi/status

# Camera topology
media-ctl -p
```

### Read Sensor Registers Directly

```bash
# Read sensor ID register (0x3148) - should return model info
sudo i2cget -y 10 0x1a 0x3148 w

# Read standby register (0x3000)
sudo i2cget -y 10 0x1a 0x3000
```

### Common Issues

| Symptom | Possible Cause | Debug Command |
|---------|---------------|---------------|
| No device at 0x1a | Camera not connected / wrong port | `sudo i2cdetect -y -r 10` |
| Driver not loading | Missing kernel headers | `ls /lib/modules/$(uname -r)/build` |
| Overlay not applied | extlinux.conf not updated | `cat /proc/device-tree/overlay-name` |
| Stream timeout | MIPI timing issue | `dmesg \| grep nvcsi` |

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
