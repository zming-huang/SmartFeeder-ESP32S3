#include <WiFi.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <WiFiManager.h> 
#include "time.h"
#include <ESP32Servo.h>
#include <Adafruit_NeoPixel.h> 
#include "HX711.h"

// --- NTP 配置 ---
const char* ntpServer = "ntp.aliyun.com"; 
const long  gmtOffset_sec = 8 * 3600;     
const int   daylightOffset_sec = 0;       

// --- 引脚定义 ---
const int IN1 = 1, IN2 = 2, IN3 = 4, IN4 = 5; 
const int SERVO_PIN = 6;                      
const int HX711_DOUT = 7;                     
const int HX711_SCK = 8;                      
const int RGB_PIN = 48;                       
const int NUM_LEDS = 15;

// --- 状态机与对象 ---
enum FeedState { IDLE, FEEDING, ANTI_BLOCK, STOP_FEED, DOG_EATING };
FeedState currentState = IDLE;

Servo myServo;
Adafruit_NeoPixel pixels(NUM_LEDS, RGB_PIN, NEO_GRB + NEO_KHZ800);
HX711 scale;
WebServer server(80); // 开启 80 端口的网页服务器

// --- 核心用户配置变量（支持网页修改） ---
const float calibration_factor = 655.19; 
float max_bowl_weight = 50.0;       // 默认投喂分量 50g
int feedCountSetting = 2;           // 默认单日投喂次数 2 次
int feedHours[4] = {8, 19, -1, -1}; // 默认投喂时间（最多支持每日4次，-1表示禁用）

// --- 【已修复】补全遗漏的底层硬件控制变量 ---
int servoAngle = 0;
int servoDirection = 1;
unsigned long lastServoTime = 0;
const int servoInterval = 10;
int hue = 0;

// --- 数据统计变量 ---
float current_weight = 0.0;
int lastFedHour = -1; 
bool isWiFiConnected = false;

// 狗子吃饭时间统计
unsigned long eatStartTime = 0;
int lastEatDurationSeconds = 0;   // 狗子上一顿饭吃了多少秒
float foodBeforeEat = 0.0;        // 吃饭前的食物克数

// 函数声明，防止编译器找不到
void handleRoot();
void handleSave();
void checkTimer();
void triggerFeeding(String triggerType);
void moveStep(bool clockwise);
void stopMotor();
void setLightColor(uint32_t color);

void setup() {
  Serial.begin(115200);
  
  pinMode(IN1, OUTPUT); pinMode(IN2, OUTPUT);
  pinMode(IN3, OUTPUT); pinMode(IN4, OUTPUT);

  myServo.attach(SERVO_PIN, 500, 2400);
  myServo.write(0); 
  
  pixels.begin();
  pixels.setBrightness(50);
  setLightColor(pixels.Color(0, 0, 255)); // 蓝灯：等待配网

  scale.begin(HX711_DOUT, HX711_SCK);
  scale.set_scale(calibration_factor);
  Serial.println("正在进行初次绝对零点校准...");
  scale.tare(); 

  // WiFiManager 手机配网
  WiFiManager wm;
  wm.setConfigPortalTimeout(180); 
  if (!wm.autoConnect("DogFeeder-Setup")) {
    setLightColor(pixels.Color(255, 165, 0)); 
    isWiFiConnected = false;
  } else {
    setLightColor(pixels.Color(0, 255, 0)); 
    isWiFiConnected = true;
    configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);
    
    // 注册网页路由与启动 Web 服务
    server.on("/", handleRoot);
    server.on("/save", handleSave);
    server.begin();
    Serial.print("🌐 交互控制页面已启用，请在浏览器输入投喂器 IP: ");
    Serial.println(WiFi.localIP());
  }
}

void loop() {
  // 1. 处理网页请求
  if (isWiFiConnected) {
    server.handleClient();
  }

  // 2. 高频更新重量
  if (scale.is_ready()) {
    float raw_w = scale.get_units(1);
    current_weight = (raw_w < 0.40 && raw_w > -0.40) ? 0.00 : raw_w; 
  }

  // 3. 核心控制状态机调度
  switch (currentState) {
    
    case IDLE:
      if (isWiFiConnected) checkTimer();
      // 串口 'F' 兜底触发
      if (Serial.available() > 0 && Serial.readStringUntil('\n').indexOf('F') >= 0) {
        triggerFeeding("[手动触发]");
      }
      break;

    case FEEDING:
      moveStep(true); 
      if (current_weight >= (max_bowl_weight - 2.0)) {
        currentState = ANTI_BLOCK; 
      }
      break;

    case ANTI_BLOCK:
      for (int i = 0; i < 500; i++) { moveStep(false); delayMicroseconds(1200); }
      currentState = STOP_FEED;
      break;

    case STOP_FEED:
      stopMotor();          
      myServo.write(0);     
      setLightColor(pixels.Color(0, 255, 255)); // 变青色：进入狗狗进食监测状态
      
      // 记录狗狗开始吃饭的初始数据
      foodBeforeEat = current_weight;
      eatStartTime = millis(); 
      currentState = DOG_EATING; 
      Serial.println("📊 放粮完毕，开始监测狗子进食耗时...");
      break;

    case DOG_EATING:
      // 进食行为监测逻辑
      if (current_weight <= 2.0 || (millis() - eatStartTime > 600000)) {
        unsigned long duration = (millis() - eatStartTime) / 1000;
        
        if (duration > 5) {
          lastEatDurationSeconds = duration;
          Serial.printf("🐕 狗子吃完了！本次进食耗时: %d 秒。\n", lastEatDurationSeconds);
        }
        
        setLightColor(pixels.Color(0, 255, 0)); // 恢复绿灯空闲
        currentState = IDLE;
      }
      break;
  }
}

// --- ⏰ 定时与多时段触发逻辑 ---
void checkTimer() {
  struct tm timeinfo;
  if(!getLocalTime(&timeinfo)) return;

  int currentHour = timeinfo.tm_hour;
  int currentMin  = timeinfo.tm_min;

  // 循环检查用户设定的前 N 次投喂时间
  for (int i = 0; i < feedCountSetting; i++) {
    if (feedHours[i] != -1 && currentHour == feedHours[i] && currentMin == 0) {
      if (lastFedHour != currentHour) { 
        lastFedHour = currentHour; 
        triggerFeeding("[📅 计划定时触发]");
      }
    }
  }
  if (currentMin != 0) lastFedHour = -1; 
}

void triggerFeeding(String triggerType) {
  Serial.print("\n" + triggerType + " 正在检查残余量: ");
  Serial.print(current_weight, 1);
  Serial.println(" g");

  if (current_weight >= max_bowl_weight) {
    Serial.println("❌ 警告：残余充足（>=50g），取消本次投喂！");
    setLightColor(pixels.Color(255, 0, 0)); 
    delay(3000);
    setLightColor(pixels.Color(0, 255, 0)); 
  } else {
    float need_to_add = max_bowl_weight - current_weight;
    Serial.print("💡 智能计算：需补投 "); Serial.print(need_to_add, 1); Serial.println(" g。开始放粮...");
    setLightColor(pixels.Color(255, 165, 0)); 
    currentState = FEEDING;
  }
}

// --- 🌐 WEB 服务器 HTML 交互页面前端设计 ---
void handleRoot() {
  String html = "<!DOCTYPE html><html><head><meta charset='UTF-8'><meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<title>智能喂狗控制台</title>";
  html += "<style>body{font-family:sans-serif; background:#f4f7f6; color:#333; text-align:center; padding:20px;}";
  html += ".card{background:white; padding:20px; border-radius:10px; box-shadow:0 4px 6px rgba(0,0,0,0.1); max-width:400px; margin:20px auto; text-align:left;}";
  html += "h1{color:#2c3e50; text-align:center;} .btn{display:block; width:100%; padding:10px; background:#2ecc71; color:white; border:none; border-radius:5px; font-size:16px; cursor:pointer;}";
  html += "input[type='number']{width:90%; padding:8px; margin:10px 0; border:1px solid #ccc; border-radius:4px;}</style></head><body>";
  
  html += "<h1>🐾 SmartFeeder Dashboard</h1>";
  
  // 状态卡片
  html += "<div class='card'><h2>📊 实时状态反馈</h2>";
  html += "<p>⚖️ 当前碗内总重: <strong>" + String(current_weight, 1) + " g</strong></p>";
  html += "<p>⏱️ 上一顿吃完耗时: <strong>" + String(lastEatDurationSeconds) + " 秒</strong></p></div>";
  
  // 设置卡片表单
  html += "<div class='card'><h2>⚙️ 参数参数设定</h2><form action='/save' method='GET'>";
  html += "<label>🍖 每次投喂分量目标 (g):</label><br><input type='number' name='weight' value='" + String(max_bowl_weight, 0) + "'><br>";
  html += "<label>🔄 每天投喂次数 (1-4次):</label><br><input type='number' name='count' min='1' max='4' value='" + String(feedCountSetting) + "'><br>";
  
  for(int i=0; i<4; i++) {
    html += "<label>⏰ 时段 " + String(i+1) + " 投喂时间 (几点/24H):</label><br>";
    html += "<input type='number' name='h" + String(i) + "' min='0' max='23' value='" + String(feedHours[i] == -1 ? 0 : feedHours[i]) + "'><br>";
  }
  
  html += "<button type='submit' class='btn'>💾 保存设置并应用</button></form></div>";
  html += "</body></html>";
  
  server.send(200, "text/html", html);
}

// --- 【已修复】修改 getArg 为规范的 server.arg ---
void handleSave() {
  if (server.hasArg("weight")) max_bowl_weight = server.arg("weight").toFloat();
  if (server.hasArg("count")) feedCountSetting = server.arg("count").toInt();
  for(int i=0; i<4; i++) {
    if (server.hasArg("h" + String(i))) {
      feedHours[i] = server.arg("h" + String(i)).toInt();
    }
  }
  // 如果设置的次数小于4，把超出次数的槽位关闭
  for(int i = feedCountSetting; i < 4; i++) {
    feedHours[i] = -1;
  }
  
  // 返回成功提示并跳回主页
  String s = "<html><meta charset='UTF-8'><body><script>alert('参数保存成功！'); window.location.href='/';</script></body></html>";
  server.send(200, "text/html", s);
}

// --- 电机与灯光驱动底层 ---
void moveStep(bool clockwise) {
  static int currentStep = 0;
  const int stepSequence[8][4] = {{1,0,0,0},{1,1,0,0},{0,1,0,0},{0,1,1,0},{0,0,1,0},{0,0,1,1},{0,0,0,1},{1,0,0,1}};
  if (clockwise) currentStep++; else currentStep--;
  if (currentStep > 7) currentStep = 0;
  if (currentStep < 0) currentStep = 7;
  
  digitalWrite(IN1, stepSequence[currentStep][0]);
  digitalWrite(IN2, stepSequence[currentStep][1]);
  digitalWrite(IN3, stepSequence[currentStep][2]);
  digitalWrite(IN4, stepSequence[currentStep][3]);

  if (currentState == FEEDING && (millis() - lastServoTime > servoInterval)) {
    servoAngle += servoDirection; if (servoAngle >= 90 || servoAngle <= 30) servoDirection *= -1; 
    myServo.write(servoAngle);
    hue += 512; pixels.fill(pixels.gamma32(pixels.ColorHSV(hue))); pixels.show();
    lastServoTime = millis();
  }
  delayMicroseconds(1000); 
}

void stopMotor() {
  digitalWrite(IN1, LOW); digitalWrite(IN2, LOW); digitalWrite(IN3, LOW); digitalWrite(IN4, LOW);
}

void setLightColor(uint32_t color) { pixels.fill(color); pixels.show(); }