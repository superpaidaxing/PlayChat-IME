# 0.2.0 beta 1 验证范围

交付文件为 `PlayChat-IME-win-x64-0.2.0-beta.1-unsigned.exe`，89,944,380 字节。
SHA256：`bf36661eece4a88cc2d030baf57a4302d5553799cf8f76160ac56f1cdb021d40`。
安装载荷清单为 111 个文件、283,132,693 字节，不含安装器额外生成的卸载文件。
源码基线为 `897b10180b9d086a4cd4b4f08f9a5cdb61a093b4`，对应修改和依赖源码随归档提供。

2026-11-14 在 Debian 13、Clang/LLD 19、MSVC/Windows SDK sysroot 下完成 Release 交叉构建。
Server、设置及配套工具为 x64；TSF DLL 分别为 x64 和 x86，均为静态 CRT。
不包含测试诊断 Server、PDB、个人密钥、日语词库、语音模型或 Watchdog。

通过的检查：

- 96 项 portable 用例，含中文草稿、候选／整句回车区分、超时、重试、会话及原文变化、容量与回复验证。
- 21 项 Windows 按键、焦点、重连、组合写入等测试，通过 Wine 运行。
  其中翻译提交使用实际生产方法体与内存文本存储替身，覆盖错误原文、未确认拼音、拒绝写入、成功后确认与重复结果。
  这不等于真实 Windows 宿主的 TSF 验收。
- Linux IPC 契约检查与 x64/x86 Windows ABI 可执行测试均通过。
- 注册表清理测试使用进程内 HKCU 重定向，保留模拟原版输入法，只移除 PlayChat 自己的记录。
- 6 项独立 Windows 检查通过：双架构 IPC、注册表清理、WinHTTP/curl 断网限制、实际模型桥接和 Wine 注册环境诊断。
- 最终安装包载荷逐文件 SHA256 一致；安装出的正式 Server 与真实词库、随包 Node/WASM/模型在隔离网络中跑通
  拼音 `nihao` → “你好” → 标点 → 回车 → 与原文匹配的英文结果。
  另检查新旧握手、不兼容版本拒绝、断开重连和能力协商。
- 同一安装器的重装保留了已有用户词库，卸载移除了自己的记录和程序，并保留模拟的原版输入法记录与用户数据。

断网测试使用独立 `unshare --net` 命名空间，只留 loopback，先证明 IPv4/IPv6 没有互联网路由，
再在 Xvfb/Wine 中运行。运行日志中的内存为 Wine PE 进程在 Linux 的 RSS：后端约 64.2 MiB、
翻译进程约 320～324 MiB、两者合计峰值约 384～388 MiB。此数值不含游戏内 TSF 映射等开销，
也不是原生 Windows 工作集实测。翻译进程按请求启动，结束后释放。

必须保留的限制：

- **标准安装测试在 Wine 注册阶段失败并回滚。** 单独的环境探针确认
  `ITfInputProcessorProfileMgr::RegisterProfile` 返回 `0x80004001 / E_NOTIMPL`。
- `install_probe.py --wine-payload-only` 仅在隔离测试里确认这两个已知的 Wine 注册错误，
  用于检查实际安装文件、离线推理和卸载；正式安装器没有加入绕过注册失败的选项。
  **不能把这项载荷检查称作系统注册、输入法切换或完整安装验收通过。**
- 尚未执行真实 Windows 的安装、Win+空格切换、候选显示、宿主编辑会话与焦点取消、按住回车实测，
  也没有执行 Dota 2、独占全屏、管理员游戏、网吧或跨账户安装验收。
- 原上游完整 Server 功能套件尚未运行；本轮运行的是上述 96 项 portable 和定向集成检查。
- 安装包未签名，Server 的 `uiAccess=false`。本测试按同一管理员账户安装；
  换用其他管理员凭据提升权限及多用户数据目录行为不在已验证范围内。
- Tiny 模型保持原版，尚未进行后训练；模型返回英文不代表游戏术语翻译准确。

测试入口为 `playchat/tests/`、`windows/tests/`、`server/tests/portable/` 和 `tests/pipe-probe/`。
实际 Windows 试用步骤见项目根的 `PlayChat输入法试用_0.2.md`。
