# Foundation Sunshine (Lumen Web Play 移植版)

[![Latest Release](https://img.shields.io/github/v/release/trimbit/foundation-sunshine?include_prereleases&sort=date)](https://github.com/trimbit/foundation-sunshine/releases)
[![Auto Sync](https://img.shields.io/github/actions/workflow/status/trimbit/foundation-sunshine/lumen-auto-sync.yml?label=Auto%20Sync)](https://github.com/trimbit/foundation-sunshine/actions/workflows/lumen-auto-sync.yml)
[![License: GPL-3.0](https://img.shields.io/badge/License-GPL--3.0-blue.svg)](../LICENSE)

**简体中文** | [English](README.en.md) | [上游 Foundation Sunshine 完整文档](../README.md)

## 这是什么

本仓库是基于 [AlkaidLab/foundation-sunshine](https://github.com/AlkaidLab/foundation-sunshine) 维护的 Windows 移植分支（`lumen-main`），自动跟踪上游 Release 变基构建。

它专门负责将 Apple Silicon macOS 串流服务端 [trimbit/lumen](https://github.com/trimbit/lumen) 中的 **内置 WebRTC 网页端 `/play`** 与 **沙箱文件传输 `/api/files/*`** 模块移植到 Windows 宿主机；两者是不同上游的独立服务端，本仓完整保留上游 Foundation Sunshine 的桌面控制面板、NVENC / AMF / QSV 编码、Zako 虚拟屏、动态 HDR、DualSense 与 RTX/DLSS 适配（完整功能说明请查阅 [上游 README](../README.md)）。

---

## 相对上游新增了什么

- **内置浏览器客户端（`/play`）**：任意现代浏览器访问 `https://<Windows主机IP>:47990/play` 即可建立 WebRTC 串流，无需安装 Moonlight 客户端；支持 AV1 / H.265 / H.264（码率上限 500 Mbps）、画面适配模式、场景预设、自定义虚拟按键、剪贴板同步、Windows 主机快捷操作、PWA 全屏以及自建 STUN/TURN（含 Coturn HMAC-SHA1 短期动态凭据）。
- **沙箱文件传输（`/api/files/*`）**：可在 `/play` 网页端直接上传或下载 Windows 宿主机文件；默认根目录为 `~/Downloads/Lumen`，可选开启用户目录浏览（内置敏感路径过滤）。
- **静音门控与安全加固**：移植音频静音门控、剪贴板 Blob 白名单与 XSS 防护、WebRTC 并发会话上限等安全加固。
- **增量补丁包与自动同步**：每日自动检测上游新 Release 变基编译，同步产出轻量增量补丁包（`Patch-x64.zip`）、完整安装包（`WindowsInstaller.exe`）与便携版（`Portable-x64.zip`）。

---

## 怎么使用

> **网络连接提示**：本服务仅提供自托管服务端，不内置中转服务器；局域网可直接连接，跨网访问请自行解决组网（如 Tailscale、ZeroTier、EasyTier、WireGuard 等，或自建 STUN/TURN）。

### 方式一：增量补丁包（推荐已安装上游 Foundation Sunshine 的用户）

补丁包仅包含增强版 `sunshine.exe`、`/play` 网页端资源与一键脚本，不重装驱动与控制面板，且可随时无损还原为纯原版：

1. 从本仓 [Releases](https://github.com/trimbit/foundation-sunshine/releases) 下载对应版本的 `Sunshine-Lumen.*.Patch-x64.zip` 并解压。
2. 双击 **`install-patch.bat`**（自动申请管理员权限、停止服务、备份原版 `sunshine.exe`、写入补丁并重启服务）。
   - 如使用便携版，将 Sunshine 文件夹直接拖到 `install-patch.bat` 上，或在提示时输入目录路径。
3. **一键卸载补丁（还原纯原版）**：双击解压包里的 `uninstall-patch.bat`（或安装目录内自动留存的 `uninstall-lumen-patch.bat`），即可停服务、还原原版 `sunshine.exe`、清理 `/play` 资源并重启服务，**配置文件、游戏库与 Moonlight 配对状态全部保留**。

### 方式二：完整安装包 / 便携版（推荐首次安装或一站式升级）

- **安装版**：从本仓 [Releases](https://github.com/trimbit/foundation-sunshine/releases) 下载 `Sunshine-Lumen.*.WindowsInstaller.exe` 直接运行。与上游共用同一 Inno Setup `AppId`，无论当前安装的是上游原版还是本仓旧版均可原地覆盖升级，自动保留配置与配对；卸载可在 Windows「设置 → 应用」中完成，或重新运行上游原版安装包直接退回原版。
- **便携版**：下载 `Sunshine-Lumen.*.Portable-x64.zip` 解压即用，自带 `uninstall_portable.bat`。

### 连接与推荐客户端

- **内置网页端（免安装）**：在客户端浏览器打开 `https://<Windows主机IP>:47990/play`，首次访问放行自签名 HTTPS 证书警告，使用后台管理员账号登录即可串流。
- **Moonlight 系客户端**：配对与常规设置同 [上游文档](../README.md)。推荐客户端：
  - **iOS / iPadOS / tvOS**：[VoidLink](https://github.com/The-Fried-Fish/VoidLink-previously-moonlight-zwm)
  - **Android / 桌面增强**：[Moonlight V+](https://github.com/qiin2333/moonlight-vplus)
  - **全平台通用**：[Moonlight 官方客户端](https://moonlight-stream.org/)

### 新增配置项（`sunshine.conf`）

| 配置项 | 默认值 | 说明 |
|--------|--------|------|
| `web_file_transfer_dir` | `~/Downloads/Lumen` | `/play` 文件传输默认根目录 |
| `web_files_allow_home` | `disabled` | 设为 `enabled` 时允许浏览用户主目录（内置敏感路径过滤） |

WebRTC STUN / TURN 与自定义证书配置与 [trimbit/lumen](https://github.com/trimbit/lumen/blob/main/docs/webrtc-public-direct.md) 保持一致。

---

## 注意事项

- **网络安全**：`:47990` 同时提供 `/play`、管理后台与文件传输接口，请仅在局域网或 VPN 内访问，勿直接暴露于公网。
- **补丁版本匹配**：使用增量补丁包时，建议本机已安装的 Foundation Sunshine 版本与补丁对应上游版本号一致（脚本会自动检测并在不一致时提示确认）；跨大版本建议直接运行完整 `WindowsInstaller.exe` 覆盖升级。
- **问题反馈分流**：上游 Foundation Sunshine 本体功能（编码、虚拟屏、HDR、DualSense、桌面面板等）请前往 [AlkaidLab/foundation-sunshine/issues](https://github.com/AlkaidLab/foundation-sunshine/issues) 反馈；仅 `/play` 网页端、文件传输、补丁脚本及本仓自动构建相关问题请在本仓提交 Issue。
- **许可与致谢**：本项目遵循 [GPL-3.0](../LICENSE) 许可，核心 Windows 服务端能力归功于 [AlkaidLab/foundation-sunshine](https://github.com/AlkaidLab/foundation-sunshine) 与 [LizardByte/Sunshine](https://github.com/LizardByte/Sunshine)。
