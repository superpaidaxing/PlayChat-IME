# PlayChat：打中文、发英文的游戏输入法（Dota 2 版）

在 Windows 游戏聊天框里用拼音打中文，按回车，框里出现的是英文。整句翻译在本机完成，不需要联网，也不读游戏内存、不自动发送消息：英文落进输入框后，发不发由你自己按游戏的发送键。

这是一个**系统级 TSF 输入法**，不是悬浮翻译窗。它基于开源的[水杉输入法](https://github.com/metasequoiaime/msime-windows)（GPL-3.0）二次开发，翻译用 Mozilla Bergamot 引擎加一个针对 Dota 2 聊天后训练的中英小模型（约 44 MB）。

> 适合：在东南亚、欧美服务器打 Dota 2，想用英文跟队友沟通，又不想切窗口翻译的玩家。
> 不适合：要求翻译 100% 准确的场合。见下文“已知不足”。

## 用起来是什么样

1. 切到 PlayChat 输入法，正常打拼音选字，比如 `woazhanghaole` → “我A杖好了”。
2. 句子打完按回车。
3. 输入框里变成 `my Aghs is ready`，再按游戏的发送键发出去。

下面是公开版安装包里的翻译进程在断网状态下的原样输出（[复现脚本](docs/playchat/demo.mjs)）：

| 你打的 | 输入框里得到的 |
|---|---|
| 我A帐好了，可以打了 | my Aghs is ready, we can fight |
| 先出跳刀再出黑皇 | go Blink first then BKB |
| 敌法师在刷野，先别抓 | AM is farming jungle, don't gank yet |
| 还差300块钱出跳刀 | only 300 gold for Blink |
| 今天火枪很肥 | Sniper is farmed today |
| 这个限制太多了 | There are too many limits |
| 卡尔天伙没中，等我A帐好了再打 | Invoker Sun Strike no mid, wait for my Aghs then fight ❌（“没中”译错） |
| 冰女大的时候打断她 | Clemant interrupts when it's up ❌ |

（“A帐”“天伙”是拼音选错字的写法，也能认出来；“限制”没有被当成英雄“先知”。后两句是本机小模型翻车的例子：第一句接上云端中转后能译对（Invoker Sun Strike missed, wait till my Aghs is up then fight），第二句云端也漏掉了 CM。）

## 下载

到 [Releases](../../releases) 下载 `PlayChat-IME-win-x64-<版本>-opensource.exe`，Windows 10/11 x64，需要管理员权限安装。

- 安装包**没有代码签名**，Windows 可能弹出 SmartScreen 提示，点“更多信息 → 仍要运行”。介意的话请自行从源码构建。
- 安装后用 `Win + 空格` 切换到“PlayChat 本地翻译输入法”。
- 开源公开版**不带云端**：所有翻译都在本机。想让长句走大模型，可以自建中转，见 [playchat/cloud-relay](playchat/cloud-relay/README.md)。

## 它是怎么工作的

```
游戏输入框 ◀── TSF 提交英文 ── PlayChatImeTsf.dll（32/64 位，宿主进程内）
                                      │ 命名管道
                                      ▼
                             PlayChatImeServer.exe（C++，拼音引擎 + 候选 + 整句草稿）
                                      │ stdin/stdout
                                      ▼
                     Node worker（translator/worker.mjs，随包 Node 运行时）
                       ├─ 战术短句规则：命中直接出英文（中位数约 6 ms）
                       ├─ 词库匹配：1837 条英雄/装备/技能/黑话，带优先级和同音容错
                       ├─ Bergamot WASM + Dota 2 后训练模型：其余整句（0.1～1 秒）
                       └─ 可选：自建云端中转，长句 2.5 秒内回来就用大模型译文
```

几个关键设计：

- **三个回车分开**：选候选的回车、确认翻译的回车、游戏的发送键互不混淆。翻译期间焦点或原文变了，旧结果作废，不会把译文塞进别的窗口。
- **词库一份源头，两处使用**：`research/lexicon/build_playchat_lexicon.py` 同时生成翻译词表（`playchat/translator/dota_terms.json`）和拼音补丁（`playchat/dota/dota_dictionary.tsv`）。
  - 翻译词表的优先级：自定义 > 黑话 > 技能 > 装备 > 英雄 > 机制 > 官方技能名。同一位置先比写法长短，再比优先级。
  - 同音容错：“A帐”“阿杖”认成 A杖（Aghs），“天伙”认成天火。“限制”“小于”这类真词，以及“今天火枪”这种跨词情况，不会被误认。
  - 拼音补丁：`azhang` 首选 A杖，`tiaodao` 首选跳刀；但不会把“限制、大于、不到”这种常用词挤下首位。
- **自定义词表**：安装目录里的“编辑自定义词表.cmd”，一行一条 `中文<Tab>English`，优先级最高，保存后下一句生效。
- **翻译日志默认关闭**，打开后也只写在本机数据目录。

## 测试结果

测试集在 [research/eval](research/eval)，评测方法和完整记录在 [docs/playchat](docs/playchat)。

| 测试 | 结果 |
|---|---|
| 外号、技能、错字句 40 句，要点全部译对（纯本机） | 词库升级前 62.5% → 现在 72.5% |
| 同上，加自建云端中转（MiniMax-M3.1-Flash） | 62.5% → 90% |
| 长句集 1（100 句）/ 长句集 2（50 句），每段都翻出来 | 81% / 88% |
| 战术短句回车到出英文（Wine，断网） | 中位数 6 ms |
| 模型整句（2 核 Linux 服务器，断网，上表 8 句） | 0.1～1.1 秒 |

- 外号测试集是在匹配器设计完成之后才写的，只能说明这些说法覆盖到了，不代表真实聊天也有这么高。
- 作者实际进 Dota 2 打了十几条，大约八成可以直接用。

## 已知不足

- 只认拼音完全相同的错字。平翘舌（z/zh）、前后鼻音（an/ang）这类打错拼音的情况认不出。
- 本机小模型对长句、口语化和少见说法仍会译偏；英雄、技能名主要靠词库兜底。
- 词库替换偶尔会把小模型带偏：“白牛冲上路了，小心”完整流程译成 `Bara Cullapse is top, care`，纯模型反而是 `Bara gank top, care`。
- Windows 真机安装、切换和 Dota 2 内上屏，作者自己在一台电脑上试过。其他游戏、独占全屏、网吧环境都没有系统测试过。
- 安装包未签名。
- 只做了中文 → 英文。

## 从源码构建

见 [playchat/BUILD.md](playchat/BUILD.md)。构建还需要模型、WASM 引擎、Node 运行时和依赖源码，这些不放进 Git，打成 `PlayChat-IME-<版本>-build-inputs.tar.gz` 放在 Release 里。

只想改翻译逻辑的话，不用编 C++：

```sh
node --test playchat/tests/chat_pipeline.test.mjs playchat/tests/cloud.test.mjs playchat/tests/relay.test.mjs
uv run --with pypinyin python research/lexicon/build_playchat_lexicon.py <原版 msime.db>   # 重新生成两套词库
```

## 许可与致谢

- 本仓库沿用上游的 **GPL-3.0**，见 [LICENSE](LICENSE)。Git 历史完整保留了上游截至 `897b101` 的提交，PlayChat 的改动都在它之后。
- 上游：[水杉输入法 msime-windows](https://github.com/metasequoiaime/msime-windows)。原 README 见 [README.upstream.md](README.upstream.md)。
- 翻译引擎与基础模型：Mozilla [Bergamot](https://github.com/browsermt/bergamot-translator) / [firefox-translations-models](https://github.com/mozilla/firefox-translations-models)（MPL-2.0）；随包模型在其 zh-en 基础上针对 Dota 2 聊天后训练，同样以 MPL-2.0 发布。
- Node.js 运行时（MIT）、OpenCC、cpp-pinyin 等第三方组件的许可见 [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt)。
- Dota 2 及其英雄、物品名称归 Valve 所有。本项目与 Valve 无关，也没有得到 Valve 的认可。
- 本项目的大部分代码、词库整理和测试，是作者指挥 AI 编程助手完成的。
