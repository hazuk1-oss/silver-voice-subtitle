# SilverVoice 字幕

为《白银之城》（Silver Palace）PC 版的日语、英语、韩语语音添加中文字幕。只做玩家操控角色在探索、待机、骑行和战斗中的语音字幕，不包含剧情过场，也不修改游戏音频或资源文件。

![字幕样式预览：屏幕下方的白色文字，带细描边和柔和阴影，没有背景框](docs/preview.png)

## 功能

- 一份字幕表同时支持日语、英语、韩语配音，显示探索闲聊、待机问候、骑乘语音、战斗喊话与战斗台词等可识别的语音。台词沿用现有的简体中文译文（以日语语音文本为基准），英文、韩文配音的个别措辞可能与译文略有差异。
- 字幕跟随实际播放的录音编号匹配，游戏里切换配音语言后不需要改 mod 设置。
- 语音有多个候选时，只显示引擎确认正在播放的那一条录音对应文本。
- 等待声音真正播放再显示；对骑行闲话这类延迟播放的语音会继续等待最多 75 秒。
- 默认显示在游戏所在显示器的下方中央，白字、细描边、柔和阴影，不画底框，不抢焦点、不挡鼠标。
- 自带可读性与位置设置：字幕字号、文字描边粗细、背景暗化程度、水平位置、距底部高度都能在小窗里调整并预览。
- 设置保存后，已经运行的字幕层会在约 0.2 秒内实时换样式和位置，不用重启游戏；字幕层保持鼠标穿透。
- 纯本地运行，不联网、不上传数据；除字幕表外不包含任何游戏资源文件。

当前字幕表包含 2865 条「事件 + 实际录音」映射，覆盖 19 名角色的语音：日语 955 条、英语 955 条、韩语 955 条。三种语音包共用同一套 Wwise 事件编号和 Sound 对象编号，只是每种语言的录音文件编号不同；中文字幕按同一 Sound 对象对应到各语言的实际录音。实际可显示范围取决于每条语音能否被引擎确认。

![SilverVoice 字幕设置小窗：圆角深咖色面板，左侧是黄昏街景上的实时字幕预览，右侧是文字样式与显示位置两组滑杆，底部是保存并应用按钮](docs/settings.png)

## 调整字幕样式与位置

运行 mod 文件夹里的 `settings.exe`。如果已经装了 v1.0.0，需要先完整退出并重开一次游戏加载新版 `overlay.exe`；之后调整设置就不再需要重启。

小窗左侧会用真实的字幕渲染器预览效果，右侧五条滑杆分别是：

| 项目 | 范围 | 默认 | 说明 |
| --- | --- | --- | --- |
| 字幕字号 | 70%–200%，每档 5% | 100% | 相对当前显示器上的原生字幕字号缩放，长句会自动换行 |
| 文字描边 | 0 / 1 / 2 | 1 | 0 为关闭；1 为接近原生字幕的细描边和柔和阴影；2 为加粗描边，更适合明亮背景 |
| 背景暗化 | 0%–100%，每档 5% | 0% | 在文字后面加一块半透明深色圆角底板，数值越高越暗；不会遮住整行或整屏 |
| 水平位置 | 0%–100%，每档 1% | 50% | 字幕中心在游戏屏幕上的横向位置。50% 居中，越小越靠左，越大越靠右 |
| 垂直位置（距底部） | 0%–90%，每档 0.5% | 12.5% | 字幕下边缘离游戏屏幕底部的距离占屏幕高度的比例。数值越大字幕越高 |

拖动滑杆时只有预览先变；点「保存并应用」才会写入 mod 文件夹里的 `settings.ini` 并更新游戏内字幕。「恢复默认」把五项恢复成上表默认值，仍需保存才会生效。点「关闭」时若有未保存改动，会询问是否保存。

字幕不会被拖出屏幕：靠近左右边缘或顶部时，整块字幕会自动收在游戏所在显示器内。因为字幕层要穿透鼠标点击，游戏里不能直接用鼠标拖动；位置请在小窗里用滑杆调整。

这些设置只作用于 SilverVoice 自己叠加的探索、待机、骑乘和战斗字幕，不会改动游戏原生剧情字幕，也不修改游戏资源文件。设置只存在本地 `settings.ini` 纯文本里，更新 mod 时安装脚本会保留它。

## 目前的状态与已知限制

- 已在 Windows 10/11 x64、简体中文界面、日语语音的 PC 版上实机测试。英语、韩语语音的字幕表已按 1.0.0.20 语音包完成离线核对，实机覆盖情况仍以打开字幕过的语音为准。游戏版本更新后，事件编号或录音编号可能变化，需要更新 `subs.tsv`。
- 只显示引擎明确报告「正在播放哪条录音」或「确认正在发声」的语音。骑行飞行、长延迟骑行闲话会在触发后等待最多 75 秒，等引擎报告实际录音再显示，不在事件触发当刻抢跑。引擎始终不返回播放信息的语音不会显示；宁可漏一条，也不猜一句不该出现的台词。
- 不包含剧情过场、菜单语音试听、其他角色剧情对白；游戏原生已有的字幕保持原样。
- 默认样式模仿原生白色正文字幕，不显示黄色说话人名字。字幕表不含可靠的显示名，强行添加可能叫错人。可读性滑杆只调节内容和描边，不改变这一点。
- mod 通过 UE4SS 在游戏进程内加载原生 DLL，并只给 Wwise `PostEvent` 的位置查询标志加位，不写游戏目录里的原始文件。它仍可能与游戏更新或反作弊策略冲突，使用风险自担；请先备份存档与 `mods.txt`。

## 环境要求

- Windows 10/11 x64。
- 已安装并能正常加载 mod 的 UE4SS。**本仓库不包含 UE4SS**，请按你所使用的游戏客户端说明安装。
- 游戏语音语言设为「日语」「英语」或「韩语」，文本语言为「简体中文」。使用英语或韩语语音前，请先在游戏内下载完对应的语音包。
- 不需要安装 Python、.NET Runtime 或额外的 Visual C++ 运行库；`overlay.exe` 已静态链接运行库。

## 安装

请先完全退出游戏。

### 方式一：脚本安装（推荐）

从 Releases 下载发布包并解压。打开 PowerShell，进入解压后的目录，把路径换成你的游戏 `Binaries\Win64` 目录（其中应能看到 `ue4ss` 文件夹）：

```powershell
powershell -ExecutionPolicy Bypass -File .\install.ps1 -GameWin64Dir "D:\Games\Silver Palace\SilverPalace\Binaries\Win64"
```

也可以直接双击或在 PowerShell 中运行 `install.ps1`，按提示粘贴目录。脚本会：

1. 检查游戏未在运行、`ue4ss\Mods` 存在。
2. 把旧版 `VoiceSubtitle` 备份为 `VoiceSubtitle.bak_时间戳`，再复制新版文件；如果旧版有 `settings.ini`，会保留你的字幕设置。
3. 把 `VoiceSubtitle : 1` 注册进 `ue4ss\Mods\mods.txt`，并保留其他 mod 的设置。

如果游戏装在受保护目录且复制失败，请用管理员权限打开 PowerShell 后重试。

### 方式二：手动安装

1. 把 `VoiceSubtitle` 整个文件夹复制到：

   ```text
   <游戏安装目录>\SilverPalace\Binaries\Win64\ue4ss\Mods\VoiceSubtitle
   ```

   正确位置下应直接看到 `vsub.dll`、`overlay.exe`、`settings.exe`、`subs.tsv` 和 `Scripts\main.lua`。`settings.ini` 在你第一次保存设置后才会生成。

2. 用文本编辑器打开 `...\ue4ss\Mods\mods.txt`，确保有一行：

   ```text
   VoiceSubtitle : 1
   ```

3. 启动游戏，在设置中确认语音语言是「日语」「英语」或「韩语」。无需额外快捷键，语音开始时字幕自动出现。想改字号、描边、背景暗化或位置，双击 mod 文件夹里的 `settings.exe`。

## 卸载

退出游戏后运行：

```powershell
powershell -ExecutionPolicy Bypass -File .\uninstall.ps1 -GameWin64Dir "D:\Games\Silver Palace\SilverPalace\Binaries\Win64"
```

脚本会删除 `ue4ss\Mods\VoiceSubtitle` 并从 `mods.txt` 去掉对应行，不会动其他 mod 和安装时留下的 `.bak_*` 备份。也可以手动删除该文件夹并移除 `mods.txt` 里的 `VoiceSubtitle : 1`。

## 使用与排错

启动游戏后，mod 文件夹里会自动生成几个纯本地日志：

| 文件 | 内容 |
| --- | --- |
| `vsub_status.txt` | 核心版本、载入的字幕条数、hook 状态、overlay 进程号、已显示数量 |
| `vsub_captures.txt` | 每条已显示的字幕：时间、事件编号、录音编号、时长、文本 |
| `vsub_trace.txt` | 等待超时仍未确认的候选；不代表一定有声音 |
| `vsub_engine.txt`、`vsub_hookdiag.txt` | 引擎查询与 hook 诊断详情 |

字幕样式保存在 mod 文件夹里的 `settings.ini`，可用文本编辑器查看或删除它恢复默认。各项超出范围的值会自动收回到允许的边界。

没有任何字幕时，先看 `vsub_status.txt`：`hooks_ok=4`、`overlay_pid` 非零、`overlay_err=0` 说明两部分都加载了；再看 `entries=` 是否为 2865。`captures=` 会随着你听到并看到语音字幕而增加。

想反馈问题时，请附上游戏版本、当前使用的配音语言，以及 `vsub_status.txt` 和 `vsub_captures.txt` 的相关片段。日志可能包含屏幕上的台词文本，上传前请自行查看。

## 从源码构建

需要 MinGW-w64（含 `gcc.exe` 与 `g++.exe`）。仓库已带预编译好的 `mod\VoiceSubtitle`，普通使用者不需要构建。

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1 -GccBin "C:\mingw64\bin"
```

输出在 `build\out\VoiceSubtitle`。`overlay.exe` 使用 `-static` 静态链接，同一个可执行文件复制一份命名为 `settings.exe`；文件名是 `settings.exe` 时打开设置小窗，由资源管理器启动时用这个入口。

仓库结构：

```text
VoiceSubtitle/          可直接安装的 mod 文件夹
  Scripts/main.lua      UE4SS Lua 入口，加载原生核心
  vsub.dll              进程内语音识别、字幕表匹配、共享内存发布
  overlay.exe           GDI+ 透明置顶字幕层，读取 settings.ini
  settings.exe          与 overlay.exe 相同的可执行文件，双击打开可读性与位置设置小窗
  settings.ini          保存设置后生成：字号、描边、背景暗化、水平位置、距底部高度
  subs.tsv              字幕表：事件编号、实际录音编号、显示时长、文本
src/                    C / C++ 源码
install.ps1             安装/更新
uninstall.ps1           卸载
build.ps1               构建
third_party/minhook/    MinHook 内联 hook 库（BSD-2-Clause）
docs/preview.png        样式预览图
docs/settings.png       设置小窗截图
```

字幕表是 UTF-8、制表符分隔的文本。`#` 开头为注释；数据行依次为 `event_id`、`media_id(wem)`、`display_ms`、`text`。同一事件可对应多条录音，各占一行。表由游戏本地化文本与音频元数据离线整理，仓库不包含生成工具、解包工具或任何音频内容。

## 许可与声明

- mod 源代码采用 MIT License，见 [LICENSE](LICENSE)。
- `third_party/minhook` 采用 BSD-2-Clause，见其 `LICENSE.txt`。UE4SS 是独立项目，不随本仓库分发。
- `subs.tsv` 中的台词文本来自游戏官方简体中文本地化，版权归原权利方；它只为字幕显示与无障碍用途提供，不属于 MIT 许可范围。本仓库不含游戏音频、模型、美术或可执行文件本体。详见 [DATA-NOTICE.md](DATA-NOTICE.md)。
- 《白银之城》及所有相关名称、文本归其权利人所有。本项目是非官方的粉丝 mod，与原开发/发行方无关。
