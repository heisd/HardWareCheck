/**
 * DP83848 + STM32F407VET6  最小测试程序 (Arduino / STM32duino)
 *
 * 功能：
 *   1. 初始化 RMII 所需 GPIO（AF11）和 ETH 外设时钟
 *   2. 通过 MDIO/MDC 软件操作读取 DP83848 PHY 寄存器
 *   3. 串口打印 PHY ID，验证 MDIO 通信正常
 *   4. 每 500ms 轮询链路状态，网线插入/拔出时 LED 和串口提示
 *
 * 硬件原理图引脚对应 (RMII模式，AF11):
 *   PA1  → ETH_REF_CLK   (50MHz由外部U2提供)
 *   PA2  → ETH_MDIO
 *   PA7  → ETH_CRS_DV
 *   PB11 → ETH_TX_EN
 *   PB12 → ETH_TXD0
 *   PB13 → ETH_TXD1
 *   PC1  → ETH_MDC
 *   PC4  → ETH_RXD0
 *   PC5  → ETH_RXD1
 *
 *   LED: PE13 (Link UP = 亮)
 *
 * 开发环境：
 *   Arduino IDE + STM32duino (Arduino_Core_STM32)
 *   板卡选择：Generic STM32F4 series → STM32F407V(E-G)Tx
 *   Upload method: STLink / Serial
 *
 * 注意：PHY 地址 DP83848_PHY_ADDR 默认 0x01，
 *       如果始终读到 0xFFFF 请尝试改成 0x00。
 */

#include "stm32f4xx_hal.h"

// ─── 用户可修改区域 ────────────────────────────────────────────
#define DP83848_PHY_ADDR   0x01   // PHY 地址 (0x00 或 0x01)
#define LINK_LED_PIN       PE13   // 网线插入时亮的 LED
#define SERIAL_BAUD        115200
// ──────────────────────────────────────────────────────────────

// PHY 寄存器地址 (IEEE 802.3 标准寄存器)
#define PHY_REG_BCR        0x00   // Basic Control Register
#define PHY_REG_BSR        0x01   // Basic Status Register
#define PHY_REG_ID1        0x02   // PHY Identifier 1
#define PHY_REG_ID2        0x03   // PHY Identifier 2
#define PHY_REG_STS        0x10   // DP83848 专用: PHY Status Register

// BCR 位定义
#define PHY_BCR_RESET      0x8000
#define PHY_BCR_AUTONEG    0x1000
#define PHY_BCR_RESTART_AN 0x0200

// BSR 位定义
#define PHY_BSR_LINK_UP    0x0004
#define PHY_BSR_AUTONEG_OK 0x0020

// DP83848 预期 PHY ID (OUI = 0x080017, model = 0x09)
#define DP83848_PHY_ID1    0x2000
#define DP83848_PHY_ID2    0x5C90  // 掩码后低4位为版本号，忽略

// ─── ETH 句柄 ──────────────────────────────────────────────────
ETH_HandleTypeDef heth;
static uint8_t lastLinkState = 0xFF;

// ─── 函数声明 ──────────────────────────────────────────────────
static void eth_gpio_init(void);
static void eth_mac_init(void);
static HAL_StatusTypeDef phy_read(uint16_t reg, uint32_t *val);
static HAL_StatusTypeDef phy_write(uint16_t reg, uint32_t val);
static void phy_soft_reset(void);
static void phy_print_id(void);
static uint8_t phy_link_is_up(void);

// ══════════════════════════════════════════════════════════════
void setup() {
  Serial.begin(SERIAL_BAUD);
  delay(500);  // 等串口稳定

  Serial.println("\r\n========================================");
  Serial.println("  STM32F407 + DP83848 最小测试程序");
  Serial.println("  RMII 模式 / Arduino STM32duino");
  Serial.println("========================================\r\n");

  // LED 初始化
  pinMode(LINK_LED_PIN, OUTPUT);
  digitalWrite(LINK_LED_PIN, LOW);

  // 1. GPIO 初始化 (RMII 信号线 AF11)
  Serial.println("[1] 初始化 RMII GPIO...");
  eth_gpio_init();
  Serial.println("    OK");

  // 2. ETH 外设初始化 (只初始化 MDIO 部分, 不启动 DMA)
  Serial.println("[2] 初始化 ETH 外设时钟...");
  eth_mac_init();
  Serial.println("    OK");

  // 3. PHY 软件复位
  Serial.println("[3] PHY 软件复位...");
  phy_soft_reset();
  delay(200);
  Serial.println("    OK");

  // 4. 读取 PHY ID — 核心验证步骤
  Serial.println("[4] 读取 PHY ID (验证 MDIO 通信)...");
  phy_print_id();

  Serial.println("\r\n[5] 进入链路状态轮询循环...");
  Serial.println("    插入/拔出网线观察变化\r\n");
}

// ══════════════════════════════════════════════════════════════
void loop() {
  uint8_t linkUp = phy_link_is_up();

  if (linkUp != lastLinkState) {
    lastLinkState = linkUp;

    if (linkUp) {
      // 读速率信息
      uint32_t sts = 0;
      phy_read(PHY_REG_STS, &sts);
      uint8_t speed100 = (sts & 0x0002) ? 1 : 0;
      uint8_t fullDuplex = (sts & 0x0004) ? 1 : 0;

      Serial.print(">>> Link UP   速度: ");
      Serial.print(speed100 ? "100Mbps" : "10Mbps");
      Serial.print("  双工: ");
      Serial.println(fullDuplex ? "全双工" : "半双工");

      digitalWrite(LINK_LED_PIN, HIGH);
    } else {
      Serial.println(">>> Link DOWN (网线已拔出)");
      digitalWrite(LINK_LED_PIN, LOW);
    }
  }

  delay(500);
}

// ══════════════════════════════════════════════════════════════
// RMII GPIO 初始化 — PA1/PA2/PA7, PB11/PB12/PB13, PC1/PC4/PC5
// 全部配置为 AF11 (STM32F4 以太网复用功能)
// ══════════════════════════════════════════════════════════════
static void eth_gpio_init(void) {
  GPIO_InitTypeDef GPIO_InitStruct = {0};

  // 使能 GPIO 时钟
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();

  // ── PA1(REF_CLK), PA2(MDIO), PA7(CRS_DV) ──
  GPIO_InitStruct.Pin       = GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_7;
  GPIO_InitStruct.Mode      = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull      = GPIO_NOPULL;
  GPIO_InitStruct.Speed     = GPIO_SPEED_FREQ_VERY_HIGH;
  GPIO_InitStruct.Alternate = GPIO_AF11_ETH;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  // ── PB11(TX_EN), PB12(TXD0), PB13(TXD1) ──
  GPIO_InitStruct.Pin = GPIO_PIN_11 | GPIO_PIN_12 | GPIO_PIN_13;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  // ── PC1(MDC), PC4(RXD0), PC5(RXD1) ──
  GPIO_InitStruct.Pin = GPIO_PIN_1 | GPIO_PIN_4 | GPIO_PIN_5;
  HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);
}

// ══════════════════════════════════════════════════════════════
// ETH MAC 初始化 (仅配置到可使用 MDIO 的最小程度)
// ══════════════════════════════════════════════════════════════
static void eth_mac_init(void) {
  static uint8_t mac[6] = {0x02, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE};

  __HAL_RCC_ETH_CLK_ENABLE();

  heth.Instance           = ETH;
  heth.Init.AutoNegotiation = ETH_AUTONEGOTIATION_ENABLE;
  heth.Init.PhyAddress    = DP83848_PHY_ADDR;
  heth.Init.MACAddr       = mac;
  heth.Init.RxMode        = ETH_RXPOLLING_MODE;
  heth.Init.ChecksumMode  = ETH_CHECKSUM_BY_HARDWARE;
  heth.Init.MediaInterface = ETH_MEDIA_INTERFACE_RMII;

  if (HAL_ETH_Init(&heth) != HAL_OK) {
    Serial.println("    [ERROR] HAL_ETH_Init 失败! 请检查:");
    Serial.println("      - 50MHz REF_CLK 是否接到 PA1");
    Serial.println("      - PHY_ADDR 是否正确");
    Serial.println("      - RMII 引脚是否短路/断路");
    while (1) {
      digitalWrite(LINK_LED_PIN, !digitalRead(LINK_LED_PIN));
      delay(200);  // 快速闪烁表示错误
    }
  }
}

// ══════════════════════════════════════════════════════════════
// MDIO 读 PHY 寄存器
// ══════════════════════════════════════════════════════════════
static HAL_StatusTypeDef phy_read(uint16_t reg, uint32_t *val) {
  return HAL_ETH_ReadPHYRegister(&heth, reg, val);
}

// ══════════════════════════════════════════════════════════════
// MDIO 写 PHY 寄存器
// ══════════════════════════════════════════════════════════════
static HAL_StatusTypeDef phy_write(uint16_t reg, uint32_t val) {
  return HAL_ETH_WritePHYRegister(&heth, reg, val);
}

// ══════════════════════════════════════════════════════════════
// PHY 软件复位 (写 BCR[15]=1, 等待自动清零)
// ══════════════════════════════════════════════════════════════
static void phy_soft_reset(void) {
  uint32_t val = 0;
  uint32_t timeout = 2000;  // 最多等 2 秒

  phy_write(PHY_REG_BCR, PHY_BCR_RESET);

  // 等复位完成 (BCR[15] 自动清零)
  do {
    delay(10);
    timeout -= 10;
    phy_read(PHY_REG_BCR, &val);
  } while ((val & PHY_BCR_RESET) && timeout > 0);

  if (timeout == 0) {
    Serial.println("    [WARN] PHY 复位超时");
  }
}

// ══════════════════════════════════════════════════════════════
// 打印 PHY ID1/ID2 并验证是否是 DP83848
// ══════════════════════════════════════════════════════════════
static void phy_print_id(void) {
  uint32_t id1 = 0, id2 = 0;
  char buf[80];

  HAL_StatusTypeDef r1 = phy_read(PHY_REG_ID1, &id1);
  HAL_StatusTypeDef r2 = phy_read(PHY_REG_ID2, &id2);

  if (r1 != HAL_OK || r2 != HAL_OK) {
    Serial.println("    [ERROR] MDIO 读取失败! 可能原因:");
    Serial.println("      - PHY_ADDR 错误 (尝试改为 0x00)");
    Serial.println("      - MDC/MDIO 信号线未接好");
    Serial.println("      - DP83848 供电或复位异常");
    return;
  }

  snprintf(buf, sizeof(buf), "    PHY_ID1 = 0x%04lX", id1 & 0xFFFF);
  Serial.println(buf);
  snprintf(buf, sizeof(buf), "    PHY_ID2 = 0x%04lX", id2 & 0xFFFF);
  Serial.println(buf);

  // DP83848: ID1=0x2000, ID2=0x5C9x (x为版本号)
  if (id1 == DP83848_PHY_ID1 && (id2 & 0xFFF0) == (DP83848_PHY_ID2 & 0xFFF0)) {
    snprintf(buf, sizeof(buf),
             "    [OK] 确认是 DP83848, 版本号: 0x%01lX",
             id2 & 0x000F);
    Serial.println(buf);
  } else if (id1 == 0xFFFF && id2 == 0xFFFF) {
    Serial.println("    [ERROR] 读到全 0xFFFF, PHY 无响应!");
    Serial.println("      请检查 MDIO/MDC 连线和 PHY_ADDR 设置");
  } else if (id1 == 0x0000 && id2 == 0x0000) {
    Serial.println("    [ERROR] 读到全 0x0000, 数据总线异常!");
  } else {
    snprintf(buf, sizeof(buf),
             "    [WARN] 非标准 DP83848 ID, 实际读到: 0x%04lX 0x%04lX",
             id1 & 0xFFFF, id2 & 0xFFFF);
    Serial.println(buf);
  }
}

// ══════════════════════════════════════════════════════════════
// 读取链路状态
// 注: BSR 需读两次 — 第一次读清锁存位, 第二次读实时状态
// ══════════════════════════════════════════════════════════════
static uint8_t phy_link_is_up(void) {
  uint32_t bsr = 0;
  phy_read(PHY_REG_BSR, &bsr);  // 第一次: 清锁存
  phy_read(PHY_REG_BSR, &bsr);  // 第二次: 读实时
  return (bsr & PHY_BSR_LINK_UP) ? 1 : 0;
}

