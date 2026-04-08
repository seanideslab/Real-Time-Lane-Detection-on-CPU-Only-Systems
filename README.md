# Hardware Integration Notes
## Distributed Counter-UAV Early Warning System (IEEE TAES, Part II)

This README documents low-level hardware configuration details that are referenced in the main manuscript but omitted from the printed text to preserve page budget. It accompanies the open-source code repository for the paper:

> "Distributed Acoustic–Visual Fusion for Low-Altitude UAV Early Warning: Multi-Target Information Consensus with Fuzzy–Bayesian Threat Assessment," *IEEE Trans. Aerosp. Electron. Syst.* (submitted).

---

## Table of Contents

1. [Platform Overview](#1-platform-overview)
2. [I2S MEMS Microphone Array — Pin Mapping](#2-i2s-mems-microphone-array--pin-mapping)
3. [Device-Tree Configuration (JetPack 6 / L4T R36.3)](#3-device-tree-configuration-jetpack-6--l4t-r363)
4. [ALSA Capture Configuration](#4-alsa-capture-configuration)
5. [CPU Isolation and Real-Time Scheduling](#5-cpu-isolation-and-real-time-scheduling)
6. [PTP Time Synchronization Setup](#6-ptp-time-synchronization-setup)
7. [ROS 2 / Fast DDS QoS Profiles](#7-ros-2--fast-dds-qos-profiles)

---

## 1. Platform Overview

| Component | Specification |
|---|---|
| Edge compute | NVIDIA Jetson Orin Nano (8 GB), JetPack 6.0 (L4T R36.3) |
| OS kernel | Ubuntu 22.04 + Preempt-RT patch |
| Neural inference | Ampere GPU, Tensor Cores (YOLO11n via TensorRT) |
| CPU cluster | ARM Cortex-A78AE hex-core |
| Wireless mesh | 802.11s ad-hoc mesh (ath9k driver) |
| Time sync | Software IEEE 1588 PTP + GPS PPS (u-blox NEO-M8T) |

---

## 2. I2S MEMS Microphone Array — Pin Mapping

Each node uses four **INMP441** omnidirectional MEMS microphones (61 dB SNR, flat 60 Hz – 15 kHz, −26 dBFS sensitivity). Microphones are interfaced via **I²S** (Inter-IC Sound) on the Jetson Orin Nano 40-pin expansion header.

### Electrical connections (single microphone shown; replicate for 4-mic array)

| INMP441 Pin | Jetson Header Pin | Signal | Notes |
|---|---|---|---|
| VDD | Pin 1 | 3.3 V DC | Shared across all mics |
| GND | Pin 6 | Ground | Common reference |
| SD | Pin 38 | I2S2_SDIN | Digital audio data stream |
| SCK | Pin 12 | I2S2_SCLK | Serial bit clock |
| WS | Pin 35 | I2S2_FS | Word-select / frame-sync |
| L/R | Pin 9 (GND) | Channel select | Tie low for left channel; tie high (3.3 V) for right channel |

> **Note:** For a 4-microphone linear array, pair L/R pins: mics 1 & 3 to GND (left channel), mics 2 & 4 to 3.3 V (right channel). Use separate I2S2_SDIN lines or a TDM multiplexer depending on the number of available I2S bus instances.

---

## 3. Device-Tree Configuration (JetPack 6 / L4T R36.3)

Under JetPack 6, the Jetson Orin Nano's 40-pin header defaults all I2S pins to GPIO mode. The new U-Boot bootloader **no longer supports** dynamic device-tree overlays via `extlinux.conf FDTOVERLAYS`.

### Physical DTB merge procedure

```bash
# 1. Identify the runtime DTB and the hardware-header DTBO
RUNTIME_DTB=/boot/dtb/kernel_tegra234-p3767-0004-p3768-0000-a0.dtb
OVERLAY_DTBO=/boot/tegra234-p3767-camera-imx219-dual.dtbo   # use correct DTBO for your carrier

# 2. Merge using fdtoverlay
sudo fdtoverlay -i ${RUNTIME_DTB} -o /boot/merged.dtb ${OVERLAY_DTBO}

# For I2S audio specifically, apply NVIDIA's audio header overlay:
sudo fdtoverlay -i ${RUNTIME_DTB} \
    -o /boot/dtb/merged_audio.dtb \
    /boot/tegra234-p3767-0000-p3768-0000-audio.dtbo

# 3. Update extlinux.conf to use merged DTB
# Edit /boot/extlinux/extlinux.conf:
#   FDT /boot/dtb/merged_audio.dtb

# 4. Reboot
sudo reboot
```

> **Verification:** After reboot, `aplay -l` should list `tegra-i2s-apbif` devices. Check with `dmesg | grep i2s`.

---

## 4. ALSA Capture Configuration

After successful device-tree merge, configure ALSA for multi-channel capture:

```bash
# /etc/asound.conf
pcm.i2s_mic_array {
    type hw
    card tegra-i2s-apbif
    device 0
}

pcm.mic_array_48k {
    type plug
    slave {
        pcm i2s_mic_array
        rate 48000
        channels 4
        format S32_LE
    }
}
```

**Capture parameters used in the paper:**

| Parameter | Value |
|---|---|
| Sampling rate | 48 000 Hz |
| Bit depth | 32-bit little-endian (S32_LE) |
| Channels | 4 (2 stereo pairs mapped to 4 INMP441 mics) |
| CPU overhead | 1–2% (DMA-based, interrupt-driven) |
| Buffer size | 1024 frames (≈21.3 ms latency) |

---

## 5. CPU Isolation and Real-Time Scheduling

### Boot parameters (`/boot/extlinux/extlinux.conf`)

```
APPEND ... isolcpus=4,5 nohz_full=4,5 rcu_nocbs=4,5 irqaffinity=0-3
```

### CPU shield setup (run at startup)

```bash
# Isolate cores 4 and 5 for real-time tasks
sudo cset shield --cpu=4,5 --kthread=on

# Assign safety-island kernel to isolated cores
sudo cset shield --exec python3 -- safety_island_node.py

# I2S capture process
sudo chrt -f 95 taskset -c 4 python3 i2s_capture_node.py
```

### Thread priorities

| Task | Scheduling | Priority | Core |
|---|---|---|---|
| Safety-island kernel tick | SCHED_FIFO | 95 | 4 |
| I2S capture interrupt handler | SCHED_FIFO | 94 | 4 |
| Camera frame capture | SCHED_FIFO | 93 | 5 |
| MTIC consensus module | SCHED_OTHER | — | 0–3 |
| YOLO inference (TensorRT) | SCHED_OTHER | — | GPU |

---

## 6. PTP Time Synchronization Setup

### Software PTP with GPS PPS (linuxptp)

```bash
# Install linuxptp
sudo apt install linuxptp

# /etc/linuxptp/ptp4l.conf (boundary/ordinary clock, software timestamps)
[global]
clockservo               pi
time_stamping            software
tx_timestamp_timeout     10
logMinDelayReqInterval   0
logAnnounceInterval      1
logSyncInterval          0

# GPS PPS input for Grandmaster
[eth0]
masterOnly               1

# Run ptp4l
sudo ptp4l -f /etc/linuxptp/ptp4l.conf -i eth0 -m

# Discipline system clock with phc2sys (or timemaster)
sudo phc2sys -s eth0 -w -m -u 1
```

### Measured synchronization performance

| Link type | Clock offset (measured) | Spatial equivalent at 40 m/s |
|---|---|---|
| Wired Ethernet | < 50 μs | < 2 mm |
| 802.11s wireless mesh (software PTP) | 180–420 μs | ≈ 0.7–1.7 cm |
| Practical upper bound (wireless) | 500 μs | 2 cm |

> All offsets are negligible relative to the meter-level trajectory covariance of the fused MTIC estimate.

---

## 7. ROS 2 / Fast DDS QoS Profiles

QoS profiles referenced in Section VI-C of the main manuscript. Save as `qos_profiles.yaml` and load in your ROS 2 launch file.

```yaml
# qos_profiles.yaml
acoustic_doa_alerts:
  reliability: RELIABLE
  history: KEEP_LAST
  history_depth: 10
  durability: TRANSIENT_LOCAL
  deadline_ms: 100

visual_bounding_boxes:
  reliability: BEST_EFFORT
  history: KEEP_LAST
  history_depth: 1
  durability: VOLATILE
  deadline_ms: 20

mtic_consensus_matrices:
  reliability: RELIABLE
  history: KEEP_LAST
  history_depth: 5
  durability: VOLATILE
  deadline_ms: 50

emergency_interception_command:
  reliability: RELIABLE
  history: KEEP_LAST
  history_depth: 10
  durability: TRANSIENT_LOCAL
  deadline_ms: 30
```

### Fast DDS fragment size tuning (wireless mesh)

Default DDS fragmentation thresholds cause IP fragmentation on wireless links. Override in `fastdds.xml`:

```xml
<participant profile_name="distributed_cuav_participant">
  <rtps>
    <sendBufferSize>1048576</sendBufferSize>
    <receiveBufferSize>4194304</receiveBufferSize>
    <useBuiltinTransports>false</useBuiltinTransports>
    <userTransports>
      <transport_id>UDPv4_small_frag</transport_id>
    </userTransports>
  </rtps>
</participant>

<transport_descriptors>
  <transport_descriptor>
    <transport_id>UDPv4_small_frag</transport_id>
    <type>UDPv4</type>
    <maxMessageSize>1400</maxMessageSize>  <!-- below 802.11 MTU -->
    <sendBufferSize>1048576</sendBufferSize>
  </transport_descriptor>
</transport_descriptors>
```

---

## Citation

If you use this hardware configuration in your work, please cite the companion paper:

```bibtex
@article{author2025distributed,
  title   = {Distributed Acoustic--Visual Fusion for Low-Altitude {UAV} Early Warning:
             Multi-Target Information Consensus with Fuzzy--{Bayesian} Threat Assessment},
  author  = {Shang-en, Tsai},
  journal = {IEEE Trans. Aerosp. Electron. Syst.},
  year    = {2025},
  note    = {submitted}
}
```
