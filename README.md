# 🐾 SmartFeeder — 基于 ESP32-S3 的智能宠物喂食器

[![Platform](https://img.shields.io/badge/Platform-ESP32--S3-blue)]()
[![License](https://img.shields.io/badge/License-MIT-green)]()

基于 **ESP32-S3** 主控芯片的 **IoT 级智能宠物喂食器**，集成**重量闭环反馈**、**进食行为监测**、**网页控制台**与**智能补粮逻辑**。

---

## ✨ 功能特性

### 🧠 智能闭环补粮（"缺多少补多少"）

与市面上盲目旋转固定圈数的喂食器不同，本系统依靠底部的 **HX711 高精度称重传感器** 实时测量碗内重量：

- **剩粮检测** — 如果碗内剩粮 ≥50g，系统**拦截出粮**并亮起**红灯**警告，防止粮食溢出。
- **差额智能计算** — 例如碗里还剩 20g，系统自动计算需补投 **30g** 以达到 50g 目标，不浪费、不过量。

### 📱 零代码手机配网 (WiFiManager)

无需将 Wi-Fi 密码硬编码写入代码：

1. 首次开机或更换路由器时，LED 灯带亮起**蓝灯**，设备发射名为 `DogFeeder-Setup` 的无密码热点。
2. 手机连接该热点，自动弹出配置页面。
3. 选择自家 Wi-Fi 并输入密码，ESP32-S3 将其永久存入 Flash，断电不丢失。

### 📅 NTP 自动定时投喂

连接网络后自动从 `ntp.aliyun.com` 获取精准北京时间，支持：

- **每日最多 4 个投喂时段**（默认 08:00 和 19:00）。
- **单小时触发锁定** — 防止定时器在一分钟内重复触发的逻辑死锁。
- **自动反转防卡粮** — 每次出粮结束后反转 500 步，保证下次出粮顺畅。

### 🌐 局域网 Web 控制台

ESP32-S3 上运行轻量化 Web 服务器，手机或电脑浏览器输入设备 IP 即可：

- **实时监控** — 当前碗内重量、上一顿进食耗时。
- **远程配置** — 修改每日投喂次数（1–4 次）、每个时段的时间、目标分量，点击保存立即生效。
- **无需安装 App**，任何设备均可访问。

### 🐕 进食行为耗时监测

出粮结束后进入 `DOG_EATING`（进食监测）状态，通过高频捕获重量变化趋势：

- 检测狗狗何时开始进食。
- 检测狗狗何时吃完离场。
- 自动统计"这顿饭吃了多少秒"并在网页端展示，供主人远程监控宠物食欲与健康。

---

## 🔧 硬件架构

| 模块 | 型号 | 作用 | 引脚 (ESP32-S3) | 供电 |
|---|---|---|---|---|
| **主控** | ESP32-S3 开发板 | 状态机调度、Wi-Fi 网页服务器、NTP 校时、称重算法 | — | 5V |
| **称重传感器** | HX711 + 称重传感器 | 高频测量碗内绝对重量（精度 ±0.1g） | DT → **GPIO 7**, SCK → **GPIO 8** | 3.3V（ESP32 稳压） |
| **出粮电机** | 28BYJ-48 + ULN2003 驱动板 | 驱动绞龙旋转，正转推粮、反转疏通 | IN1-IN4 → **GPIO 1,2,4,5** | **外部独立 5V** |
| **截流舵机** | MG996R 金属大扭矩舵机 | 出粮时摇摆扩口，达标时死死闭合阻断惯性滑落 | PWM → **GPIO 6** | **外部独立 5V** |
| **状态指示灯** | WS2812B 炫彩灯带（15 灯珠） | 配网等待、出粮、警告、空闲等视觉反馈 | DIN → **GPIO 48** | 外部独立 5V |

> ⚠️ **硬件铁律** — 步进电机与舵机峰值电流可达 **500mA–1A**，必须使用**外部独立 5V 电源供电**，并与 ESP32 **共地 (GND)**。这是系统稳定工作的关键。

---

## 📦 引脚映射汇总

```
ESP32-S3                    外设
─────────                   ────
GPIO 1  ────────────────→   IN1 (ULN2003)
GPIO 2  ────────────────→   IN2 (ULN2003)
GPIO 4  ────────────────→   IN3 (ULN2003)
GPIO 5  ────────────────→   IN4 (ULN2003)
GPIO 6  ────────────────→   PWM (MG996R 舵机)
GPIO 7  ────────────────→   DT  (HX711)
GPIO 8  ────────────────→   SCK (HX711)
GPIO 48 ────────────────→   DIN (WS2812B)
```

---

## 💻 软件架构

### 非阻塞状态机

整个控制逻辑基于**事件驱动状态机**编写，彻底摒弃 `delay()` 阻塞函数，实现多任务并发：

| 状态 | 描述 |
|---|---|
| `IDLE` | 空闲等待定时器或手动触发，定时检查 + 串口指令监听 |
| `FEEDING` | 步进电机正转出粮，舵机同步摇摆扩口，实时监测重量 |
| `ANTI_BLOCK` | 反转 500 步疏通管道，防止卡粮 |
| `STOP_FEED` | 电机停止、舵机关闭，切换到进食监测 |
| `DOG_EATING` | 通过重量趋势检测进食起止时间，计算进食耗时 |

### 技术亮点

- **异步并发** — 基于 `millis()` 轮询，步进电机脉冲、舵机摇摆、WS2812B 彩虹灯效、Web 服务器处理在同一个 Loop 中互不干扰、丝滑并发。
- **提前截流** — 针对狗粮下落惯性，在软件中设计**提前 2g 截流**的容错控制，将最终误差控制在极小范围。
- **电机冷休眠** — 空闲状态下将所有驱动引脚拉低，彻底切断静止励磁电流，**杜绝电机发热发烫**，极大延长硬件寿命。

---

## 🚀 快速开始

### 前置准备

- [Arduino IDE](https://www.arduino.cc/en/software)（需安装 **ESP32 板级支持**）
- 所需库（通过 Arduino 库管理器安装）：
  - `WiFiManager` (tzapu)
  - `ESP32Servo` (Kevin Harrington)
  - `Adafruit NeoPixel`
  - `HX711` (bogde)
  - `DNSServer`（内置）

### 硬件接线

1. 按上方引脚映射表连接各模块。
2. 步进电机和舵机**必须使用独立 5V 电源**（不可从 ESP32 开发板取电）。
3. **所有 GND 共地**。

### 烧录固件

1. 使用 Arduino IDE 打开 `main/main.ino`。
2. 选择开发板：**ESP32S3 Dev Module**。
3. 根据需要调整 Flash 设置（PSRAM、USB CDC 等）。
4. 点击上传。

### 首次使用

1. 上电 — LED 灯带亮起**蓝灯**。
2. 手机连接 `DogFeeder-Setup` 热点。
3. 跟随 captive portal 配置家庭 Wi-Fi。
4. 设备自动重启，在浏览器输入打印的 IP 地址即可进入控制台。

---

## 🌐 Web 控制台

浏览器打开 `http://<设备IP>/`

- **实时数据**：碗内重量、上一顿进食耗时。
- **参数设置**：目标分量 (g)、每日投喂次数 (1–4)、每个时段的投喂时间。
- 点击**保存** — 所有修改即时生效，无需重启。

---

## 🛠️ 手动触发

在串口监视器（`115200 baud`）中发送字符 `F` + 换行，即可立即触发一次投喂循环。

---

## 📁 项目结构

```
SmartFeeder-ESP32S3/
├── main/
│   └── main.ino          # 完整固件（单个 sketch）
└── README.md
```

---

## 📜 许可协议

本项目基于 MIT 许可证开源。

---

---

# 🐾 SmartFeeder — ESP32-S3 Intelligent Pet Feeder

[![Platform](https://img.shields.io/badge/Platform-ESP32--S3-blue)]()
[![License](https://img.shields.io/badge/License-MIT-green)]()

An **IoT-grade smart pet feeder** built on the ESP32-S3 microcontroller, featuring a **closed-loop weight feedback system**, **behavioral eating monitoring**, **web-based control dashboard**, and **intelligent dispensing logic**.

---

## ✨ Features

### 🧠 Smart Closed-Loop Dispensing ("Feed what's missing")

Unlike traditional feeders that blindly rotate a fixed number of turns, this system uses a bottom-mounted **HX711 precision weight sensor** to measure the bowl in real time:

- **Leftover detection** — If the bowl still has ≥50g of uneaten food, the system **intercepts the feeding** and lights up a **red warning** to prevent overflow.
- **Intelligent gap calculation** — e.g., if 20g remains, only **30g** is dispensed to reach the 50g target. No waste, no overfeeding.

### 📱 Zero‑code Wi‑Fi Setup (WiFiManager)

No hard‑coded credentials. On first boot or after a router change:

1. The LED strip glows **blue** and the device broadcasts a hotspot named `DogFeeder-Setup`.
2. Connect with any phone — the captive portal opens automatically.
3. Select your Wi‑Fi and enter the password. The ESP32‑S3 stores it permanently in flash.

### 📅 NTP‑Based Scheduled Feeding

Once online, the feeder fetches accurate **Beijing time** from `ntp.aliyun.com` and supports:

- **Up to 4 configurable feeding windows per day** (default: 08:00 & 19:00).
- **One‑shot‑per‑hour lock** — prevents the timer from firing multiple times within the same minute.
- **Auto reverse‑spin** — 500 steps of reverse rotation after every feed to clear jams.

### 🌐 Web Dashboard (LAN)

A lightweight web server runs directly on the ESP32‑S3. Open the device IP in any browser to:

- **Monitor** real‑time bowl weight & last meal duration.
- **Configure** feed times, daily meal count (1–4), and target portion size — all saved instantly.
- **No app required** — works on any phone, tablet, or PC.

### 🐕 Eating Behavior Tracking

After dispensing, the system enters `DOG_EATING` state. By monitoring weight changes, it detects:

- When the dog starts eating.
- When the dog finishes and leaves.
- Total eating duration — displayed on the web dashboard so owners can remotely monitor appetite and health.

---

## 🔧 Hardware Architecture

| Module | Model | Role | Pin (ESP32‑S3) | Power |
|---|---|---|---|---|
| **Main Controller** | ESP32‑S3 Dev Board | State machine, Wi‑Fi web server, NTP, weight algorithm | — | 5V |
| **Weight Sensor** | HX711 + Load Cell | High‑frequency weight measurement (±0.1g) | DT → **GPIO 7**, SCK → **GPIO 8** | 3.3V (from ESP32) |
| **Auger Motor** | 28BYJ‑48 + ULN2003 | Drive the auger for dispensing | IN1‑IN4 → **GPIO 1,2,4,5** | **External 5V** |
| **Gate Servo** | MG996R | Swing open during feeding, seal tight on stop | PWM → **GPIO 6** | **External 5V** |
| **Status LED** | WS2812B (15 LEDs) | Visual feedback (setup, feeding, warning, idle) | DIN → **GPIO 48** | External 5V |

> ⚠️ **Critical hardware rule** — Both the stepper motor and servo can draw **500mA–1A peak current**. They **must** be powered by an **external 5V supply** with a **common GND** connected to the ESP32. This was the key fix for stability issues.

---

## 📦 Pin Mapping Summary

```
ESP32‑S3                    Peripheral
─────────                   ──────────
GPIO 1  ────────────────→   IN1 (ULN2003)
GPIO 2  ────────────────→   IN2 (ULN2003)
GPIO 4  ────────────────→   IN3 (ULN2003)
GPIO 5  ────────────────→   IN4 (ULN2003)
GPIO 6  ────────────────→   PWM (MG996R Servo)
GPIO 7  ────────────────→   DT  (HX711)
GPIO 8  ────────────────→   SCK (HX711)
GPIO 48 ────────────────→   DIN (WS2812B)
```

---

## 💻 Software Architecture

### State Machine (Non‑blocking)

The entire logic runs on an **event‑driven state machine** with zero `delay()` calls, allowing concurrent execution of:

| State | Description |
|---|---|
| `IDLE` | Waiting for timer or manual trigger. Timer checks, serial commands accepted. |
| `FEEDING` | Stepper motor running. Servo swinging. Weight monitored in real time. |
| `ANTI_BLOCK` | 500‑step reverse spin to clear jammed kibble. |
| `STOP_FEED` | Motor halted, servo closed. Transition to eating monitoring. |
| `DOG_EATING` | Weight trend analysis to detect eating start/end and compute duration. |

### Key Technical Highlights

- **Asynchronous concurrency** — `millis()`‑based polling allows stepper stepping, servo sweeping, WS2812B rainbow effects, and web server handling to run seamlessly in a single loop.
- **Early cutoff prediction** — Feeding stops **2g before** the target weight to compensate for falling kibble inertia, keeping final error minimal.
- **Motor cold sleep** — In `IDLE` state, all motor driver pins are pulled **LOW**, eliminating standby current and preventing motor overheating.

---

## 🚀 Getting Started

### Prerequisites

- [Arduino IDE](https://www.arduino.cc/en/software) with **ESP32 board support** installed.
- Required libraries (install via Arduino Library Manager):
  - `WiFiManager` (tzapu)
  - `ESP32Servo` (Kevin Harrington)
  - `Adafruit NeoPixel`
  - `HX711` (bogde)
  - `DNSServer` (built‑in)

### Hardware Setup

1. Wire all components according to the pin mapping table above.
2. Ensure the stepper motor and servo share a **dedicated 5V power supply** (not from the ESP32 board).
3. Connect all GNDs together.

### Flashing

1. Open `main/main.ino` in Arduino IDE.
2. Select board: **ESP32S3 Dev Module**.
3. Adjust flash settings if needed (PSRAM, USB CDC, etc.).
4. Upload.

### First Boot

1. Power on — the LED strip glows **blue**.
2. Connect to the `DogFeeder-Setup` Wi‑Fi network.
3. Follow the captive portal to configure your home Wi‑Fi.
4. The device reboots and the web dashboard is accessible at the printed IP address.

---

## 🌐 Web Console

Open `http://<device-ip>/` in any browser.

- **Real‑time stats**: Bowl weight, last meal duration.
- **Settings**: Target portion (g), daily meal count (1–4), per‑slot feeding hours.
- Click **Save** — all changes take effect immediately, no reboot required.

---

## 🛠️ Manual Trigger

Send the character `F` followed by a newline over the Serial Monitor (`115200 baud`) to trigger an immediate feed cycle.

---

## 📁 Project Structure

```
SmartFeeder-ESP32S3/
├── main/
│   └── main.ino          # Full firmware (single sketch)
└── README.md
```

---

## 📜 License

This project is open source under the MIT License.
