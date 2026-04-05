# DP83848 + STM32F407 最小测试程序

## 环境配置

1. 安装 **Arduino IDE 2.x**
2. 安装 STM32duino 支持包：
   - 文件 → 首选项 → 附加开发板管理器网址填入：
     `https://github.com/stm32duino/BoardManagerFiles/raw/main/package_stmicroelectronics_index.json`
   - 工具 → 开发板 → 开发板管理器 → 搜索 `STM32` → 安装

3. 开发板设置：

   | 选项 | 值 |
   |---|---|
   | 开发板 | Generic STM32F4 series |
   | Board part number | STM32F407V(E-G)Tx |
   | Upload method | STLink |
   | U(S)ART Support | Enabled (generic 'Serial') |

## 关键参数说明

| 参数 | 默认值 | 说明 |
|---|---|---|
| `DP83848_PHY_ADDR` | `0x01` | PHY 地址，读到 0xFFFF 时尝试改为 `0x00` |
| `LINK_LED_PIN` | `PE13` | 链路指示 LED，按实际修改 |
| `SERIAL_BAUD` | `115200` | 串口波特率 |

## RMII 引脚连接

| STM32F407 引脚 | 功能 | DP83848 引脚 |
|---|---|---|
| PA1 | ETH_REF_CLK | TX_CLK (Pin 1) |
| PA2 | ETH_MDIO | MDIO (Pin 31) |
| PA7 | ETH_CRS_DV | CRS_DV (Pin 44) |
| PB11 | ETH_TX_EN | TX_EN (Pin 2) |
| PB12 | ETH_TXD0 | TXD_0 (Pin 3) |
| PB13 | ETH_TXD1 | TXD_1 (Pin 4) |
| PC1 | ETH_MDC | MDC (Pin 30) |
| PC4 | ETH_RXD0 | RXD_0 (Pin 43) |
| PC5 | ETH_RXD1 | RXD_1 (Pin 44) |

> U2 (50MHz 振荡器) 必须给 PA1 提供 REF_CLK，否则 HAL_ETH_Init 会失败。

## 预期串口输出

### 正常情况
```
========================================
  STM32F407 + DP83848 最小测试程序
  RMII 模式 / Arduino STM32duino
========================================

[1] 初始化 RMII GPIO...
    OK
[2] 初始化 ETH 外设时钟...
    OK
[3] PHY 软件复位...
    OK
[4] 读取 PHY ID (验证 MDIO 通信)...
    PHY_ID1 = 0x2000
    PHY_ID2 = 0x5C90
    [OK] 确认是 DP83848, 版本号: 0x0

[5] 进入链路状态轮询循环...
    插入/拔出网线观察变化

>>> Link UP   速度: 100Mbps  双工: 全双工
>>> Link DOWN (网线已拔出)
```

### 常见错误排查

| 现象 | 可能原因 | 解决方法 |
|---|---|---|
| `HAL_ETH_Init 失败` | 50MHz REF_CLK 未到 PA1 | 检查 U2 振荡器和 PA1 连线 |
| `PHY_ID1 = 0xFFFF` | PHY 地址错误 | 将 `DP83848_PHY_ADDR` 改为 `0x00` |
| `PHY_ID1 = 0x0000` | MDIO 总线短路 | 检查 PC1/PA2 焊接 |
| Link 始终 DOWN | 变压器或 RJ45 问题 | 检查 HR911105A 焊接 |

