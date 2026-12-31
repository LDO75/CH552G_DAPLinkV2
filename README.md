# CH552G LSPIClink 固件改进版

本项目基于立创开发板官方 **LSPIClink（梁山派 DAP_link 下载器）** 工程优化开发，使用 CH552G 主控。候选版本为 `v1.0.0`，固件标识为 `CH552G-1.0.0`。

[立创官方硬件工程](https://oshwhub.com/lengyuefeng/a7c57e6d86bd47789178df3fda9219dc) · [立创官方固件源码](https://gitee.com/lcsc/lspiclink)

## 在官方工程基础上改了什么

| 功能 | 具体改动 |
| --- | --- |
| Keil 识别与 USB 重连 | 默认使用 CMSIS-DAP v2（WinUSB）。完善 Windows 驱动识别描述符，端点与中断就绪后再连接 USB，总线复位时清理旧会话。 |
| 多块调试器同时使用 | 用每颗 CH552G 的芯片 UID 生成 USB 序列号，让 Windows 和 Keil 能分别识别各块调试器。 |
| SWD 下载稳定性 | 修复匹配重试计数下溢和块传输计数截断。按实际包长检查 SWD 请求和响应，拒绝截断包与越界请求。 |
| 下载后复位与指示灯 | 增加六针板的 Cortex-M 软件复位处理。下载灯随 SWD 传输闪烁，空闲时熄灭。 |
| USB 虚拟串口 | 修正默认波特率为 115200，最高支持 115200。调整收发缓冲和 USB 调度，以改善连续收发。 |
| 异常恢复 | 加入硬件看门狗和 USB 状态检查。固件停止运行时可由看门狗复位，USB 控制器配置持续异常时会重新初始化。 |
| 固件版本 | 增加独立版本标识 `CH552G-1.0.0`，可通过 `DAP_Info 0x09` 查询。 |

## 编译与烧录

1. 安装 Keil C51，在 µVision 中打开 `KEIL/CH55x_DAPLink.uvproj`。
2. 如目录不存在，在 `KEIL` 下创建 `Objects` 和 `Listings`，然后执行 Rebuild。
3. 编译输出为 `KEIL/Objects/CH552G_DAPLink_V2.hex`。仓库提供 [同版本 HEX](firmware/CH552G_DAPLink_V2.hex) 和 [SHA-256 校验值](firmware/SHA256SUMS.txt)。
4. 按板卡设计让 CH552G 进入 ISP，通过 WCH 官方 ISP 工具写入 HEX。
5. 在 Keil MDK 的调试配置中选择 CMSIS-DAP 和 SW。接目标板前核对线序、共地及 IO 电平。立创原版板的 SWD IO 为 5 V，使用其他板型时以实际硬件为准。

## 版本与验证

CMSIS-DAP 版本查询 `DAP_Info 0x04` 返回 `2.0.0`，固件版本查询 `DAP_Info 0x09` 返回 `CH552G-1.0.0`。

本候选版已通过 Keil C51 构建及 USB、SWD、CDC、自动复位和下载灯的离线回归。看门狗超时复位、USB 故障自动重连及新版实物连续烧录仍待上板验证。较早 W3 版本曾通过两块调试器同时接入的 WinUSB 查询测试。

## 来源与授权

保留原源码版权及许可证声明。Arm CMSIS-DAP 相关文件带有 Apache-2.0 声明。立创硬件项目页标注 GPL 3.0，关联的 Gitee 固件仓库显示未指定许可证。整套固件源码及衍生 HEX 的授权范围待上游确认。本仓库的 MIT 许可仅适用于维护者有权授予 MIT 许可的自有内容。第三方代码保留原版权和许可声明。
