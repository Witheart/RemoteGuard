# RemoteGuard

轻量级 Windows 后台隐私提醒工具：当本机正在被 **ToDesk**、**向日葵（AweSun / Sunlogin）** 或 **Windows 远程桌面（RDP）** 远程控制时，在所有显示器右上角显示半透明、鼠标穿透的大号提醒水印。

## 主要特性

- **极低资源占用**：原生 C++（Win32 + GDI+）静态编译单文件 `.exe`，无外部依赖，常驻仅数 MB 内存、CPU 接近 0%。
- **仅本机可见（防远控截屏）**：默认启用 Windows `WDA_EXCLUDEFROMCAPTURE`，你面前的实体显示器会看到显眼提示，对方远控窗口画面中自动隐藏（可在托盘菜单随时切换）。
- **完全不遮挡操作**：`WS_EX_TRANSPARENT` 鼠标穿透 + `WS_EX_NOACTIVATE` 不抢焦点，完全不影响点击窗口右上角按钮。
- **多显示器同步**：支持多屏与不同 DPI 缩放，在每个屏幕的工作区右上角分别显示。
- **多信号低开销检测**：
  - **ToDesk**：自动识别安装路径，检测 `Logs\session*.xlog` 会话锁、会话子进程及被控窗口特征。
  - **向日葵（兼容 AweSun 与旧版 SunloginClient）**：增量读取最新 `log\shell*.log` 状态事件（`currentlyControlled=true/false`），不占用磁盘写入锁。
  - **Windows RDP**：通过 `SM_REMOTESESSION` 与 WTS 会话协议检测。
  - 采用防抖机制（出现即刻提醒，消失连续 2 次确认防闪烁）。
- **托盘控制菜单**（右键系统托盘盾牌图标）：
  - **预览水印效果**（也可双击托盘图标快速切换）
  - **水印透明度**（25% / 45% / 65% / 85%）
  - **水印大小**（小 / 中 / 大 / 特大）
  - **仅本机可见（防远控截屏）** 开关
  - **开机自动启动**（写入当前用户 `Run` 注册表项，无需管理员权限；移动 `RemoteGuard.exe` 到新目录后启动会自动同步更新启动路径）
  - **一键断开当前远控**：RDP 直接断开会话；ToDesk / 向日葵按需提权重启对应服务以踢掉当前连接（不影响后续再连）
  - **查看检测诊断**：查看自动识别到的远控目录、当前检测信号及可见窗口信息

## 构建与测试

需要安装 Visual Studio / Build Tools（含 MSVC x64 与 Windows SDK）：

```bat
test.bat
build.bat
```

编译产物位于 `dist\RemoteGuard.exe`，可直接复制到任意位置运行。
