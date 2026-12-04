# Lumen Windows Extension Notes (`lumen-main`)

本分支（`lumen-main`）基于上游 [AlkaidLab/foundation-sunshine](https://github.com/AlkaidLab/foundation-sunshine)，采用**非侵入式线性扩展提交栈**承载 Lumen 的浏览器 `/play` WebRTC 串流、沙盒文件传输与音频静音门控等增强功能。

> **重要原则**：请勿修改上游 `README.md` 或无关上游源码，以保证每 3 天自动 rebase 上游新版本时保持零冲突。

---

## 1. 与 Mac 仓（`../lumen`）的单向同步关系

Mac 仓（`../lumen`）是跨平台共用代码的**唯一源头**。所有共用文件通过 Mac 仓的 `scripts/sync_lumen_shared.py` 单向同步至本仓库，并由根目录 `.lumen-shared.lock.json` 锁定指纹（共 51 项）：

- **从 Mac 同步过来的共用模块（请先在 Mac 仓修改再同步，勿在本仓直接改漂移）**：
  - C++ 纯逻辑/协议核：`src/audio_silence_gate.h`、`src/web_files/web_files.{h,cpp}`、`src/webrtc/webrtc_protocol.{h,cpp}`、`src/webrtc/webrtc_rtp.{h,cpp}` 及单测 `tests/unit/test_web_files.cpp`、`tests/unit/test_webrtc_protocol.cpp`；
  - `/play` 共用内芯：`src_assets/common/play/src/` 下除 Win 薄壳外的全部 `.vue`/`.js`/`.css` 模块；
  - 前端共用单测：`tests/web/*.mjs`（不含 Win 独有的 `tests/web/test_play_shell.mjs`）；
  - 多语言 `play` 节点：`src_assets/common/play/src/locale/{en,zh}.json` 中的 `play.*`（自动保留 Win 独有 `navbar` 键）。
- **本仓独立维护的 Win 专属层（同步脚本硬保护，不会覆盖）**：
  - `/play` 薄壳与认证保护：`src_assets/common/play/src/{main.js,PlayNavbar.vue,play_base.css,play_i18n.js,play_session_guard.js}`、`tests/web/test_play_shell.mjs`；
  - Win 后端适配与托管钩子：`src/lumen_ext/*`、`cmake/lumen_ext/*`、`src/confighttp/{webrtc,web_files,play}.{h,cpp}`、`src/webrtc/{webrtc_host,webrtc_abr,clipboard_wire,webrtc_transport}.{h,cpp}`。

校验同步状态（在 Mac 仓运行）：

```bash
python3 ../lumen/scripts/sync_lumen_shared.py --check
```

---

## 2. 本地前端验证（macOS / Windows 通用）

```bash
# 运行全部 /play 单测（含 11 份同步共用单测 + Win 薄壳 test_play_shell.mjs）
node --test tests/web/*.mjs

# 验证独立 /play Vite 构建
cd src_assets/common/play && npm run build
```

---

## 3. 云端自动同步上游与 Windows 编包 CI

工作流位于 `.github/workflows/lumen-auto-sync.yml`：

- **定时跟踪**：每 3 天（`17 20 */3 * *`，北京时间凌晨 04:17）在 `ubuntu-latest` 上轻量检查上游最新 Release；仅当上游有新版本时才 rebase `lumen-main` 并触发 Windows 编译打包。
- **手动触发编译验证（不发 Release）**：
  ```bash
  gh workflow run lumen-auto-sync.yml -R hx258263787/foundation-sunshine \
    --ref lumen-main -f force_rebuild=true -f publish_release=false
  ```
- **手动触发正式发包**：将 `publish_release=true`（默认），流水线会构建 `sunshine.exe` + Lumen 单元测试 + `/play` 资源，叠加到上游官方 `Portable-x64.zip` 上并发布 `WindowsInstaller.exe` 与 `Portable-x64.zip`。
