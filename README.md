# SilverVoice 字幕

为《白银之城》（Silver Palace）PC 版的日语、中文、英语、韩语语音添加可读字幕。字幕文字的语言可以单独选择：中文使用项目听译校订版，日语、英语、韩语使用游戏官方本地化文本；设置小窗的界面语言也能独立切换为中文、日文、英文或韩文。只做玩家操控角色在探索、待机、骑行和战斗中的语音字幕，不包含剧情过场，也不修改游戏音频或资源文件。

当前正式版：`v1.0.0`（2026-12-22）。

## 快速开始

字幕安装并启动游戏后会自动显示。**mod 没有游戏内快捷键，也没有游戏内的设置按钮**；要调整字幕或打开语音图鉴，请到桌面上运行 mod 文件夹里的 `settings.exe`。

### 怎么安装

1. 先在 Steam 或游戏启动器里**完全退出游戏**。确认已安装 UE4SS 且它能正常加载 mod；本仓库不包含 UE4SS。若想看某种配音的字幕，还要先在游戏里下载好对应的语音包。
2. 打开本项目的 [Releases](https://github.com/hazuk1-oss/silver-voice-subtitle/releases/latest) 页面，下载 `SilverVoice-v1.0.0-20261223.zip`，把压缩包**完整解压**到一个普通文件夹。
3. 推荐运行解压目录里的 `install.ps1` 安装：可以直接双击，也可以打开 PowerShell 进入解压目录后执行下面的命令。把引号里的路径换成你的游戏 `Binaries\Win64` 目录（该目录里应能看到 `ue4ss` 文件夹）：

   ```powershell
   powershell -ExecutionPolicy Bypass -File .\install.ps1 -GameWin64Dir "D:\Games\Silver Palace\SilverPalace\Binaries\Win64"
   ```

   安装脚本会备份旧版、复制 mod 文件、保留已有的 `settings.ini`，并在 `ue4ss\Mods\mods.txt` 里登记 `VoiceSubtitle : 1`。如果不想用脚本，也可以按下方「方式二：手动安装」复制文件夹并登记。
4. 正常启动游戏。玩家角色在探索、待机、骑行或战斗中说话时，字幕会出现在屏幕下方，不需要按任何键。

### 怎么打开 mod 界面

1. 打开文件资源管理器，进入安装后的 mod 文件夹：

   ```text
   <游戏安装目录>\SilverPalace\Binaries\Win64\ue4ss\Mods\VoiceSubtitle
   ```

2. 双击里面的 **`settings.exe`**。这时桌面会打开「字幕设置」小窗；它不是游戏内菜单，也不需要先关闭游戏。**如果安装或更新时游戏已经在运行，请先完全退出并重新启动一次游戏**，让新版 `overlay.exe`、`vsub.dll` 和字幕表加载；之后改字号、位置、字幕语言等保存后约 0.2 秒生效，不用再重启。
3. 在小窗里操作：
   - 第一行「语音字幕」：点选哪些配音需要显示字幕（中配 / 日配 / 英配 / 韩配）。
   - 第二行「字幕语言」：选择字幕文字显示成中文、日文、英文还是韩文；中文使用听译校订版，日、英、韩优先使用游戏官方文本，官方文本缺失的条目使用汉化组辅助译文，属于非官方文本。配音和字幕文字互不影响。
   - 第三行「Language」：选择设置小窗自己的界面语言。点选后立即切换。
   - 右侧五条滑杆：调字号、描边、背景暗化和字幕位置，左边实时预览。改完点右下角 **「保存并应用」** 才会写入设置并更新游戏字幕。
   - 左下角 **「语音图鉴」**：点击进入图鉴。图鉴顶部「图鉴文本」可以切换中 / 日 / 英 / 韩文本；点一个角色卡片查看它的分类和台词。要从图鉴底部修改台词，点 **「修改字幕文件」**，会先弹出说明和四个语言按钮；选一种语言后才会用记事本打开对应的文本文件。四种语言分开存放：`texts\zh.tsv`（听译校订版）、`texts\ja.tsv`、`texts\en.tsv`、`texts\ko.tsv`。弹窗会提醒：发现错句建议把错句和正确写法发给作者统一修改，这样后续更新不会和本地修改冲突；如果自行修改、不上报，请先备份对应文件，下次更新文本时需要把改过的句子再填回去。改完保存后重新开启游戏生效。
   - 设置窗打开后会在后台检查一次 GitHub 上的最新版本。如果线上版本比本地新，左下角会显示「发现新版本 v1.0.1」这样的提示和 **「打开下载页」** 按钮；点按钮只会用浏览器打开 GitHub 发布页，不会自动下载、解压或替换本地文件。当前已是最新、检查失败或离线时不显示提示，其他功能不受影响。
4. 设置小窗右下角「关闭」会询问关闭或最小化；最小化只是把设置窗收进任务栏，游戏和字幕仍在运行。要卸载 mod，请先退出游戏，再按下方「卸载」操作。

### English quick start

SilverVoice adds readable subtitles for the player character's exploration, idle, riding and combat voice lines in the PC version of *Silver Palace*. Subtitles work with Japanese, Chinese, English or Korean voice packs. The subtitle text language is independent from the voice language: Chinese uses the project's reviewed transcription, while Japanese, English and Korean use the game's official localization text where available. Where official text is missing, the mod uses unofficial auxiliary translations by the fan team, and the Voice Atlas states this on screen. The settings window itself can be displayed in Chinese, Japanese, English or Korean.

**Install**

1. Completely close the game (including the launcher's running game process). Make sure UE4SS is already installed and can load mods; UE4SS is **not** included in this project. Download the voice pack you want to hear inside the game first.
2. Open the [Releases](https://github.com/hazuk1-oss/silver-voice-subtitle/releases/latest) page and download `SilverVoice-v1.0.0-20261223.zip`. Extract the **whole archive** to a normal folder; do not run files from inside the ZIP.
3. The recommended way is to run `install.ps1` from the extracted folder. Either double-click it and paste your game's `Binaries\Win64` path when asked, or run this from PowerShell in the extracted folder (replace the example path with your own; the folder should contain a `ue4ss` directory):

   ```powershell
   powershell -ExecutionPolicy Bypass -File .\install.ps1 -GameWin64Dir "D:\Games\Silver Palace\SilverPalace\Binaries\Win64"
   ```

   The script backs up any old version, copies the mod, keeps an existing `settings.ini`, and adds `VoiceSubtitle : 1` to `ue4ss\Mods\mods.txt` while preserving other entries. For a manual installation, copy the `VoiceSubtitle` folder from the archive to `<game>\SilverPalace\Binaries\Win64\ue4ss\Mods\VoiceSubtitle` and add `VoiceSubtitle : 1` to `mods.txt` in that `Mods` folder. The installed folder must contain `vsub.dll`, `overlay.exe`, `settings.exe`, `voice_map.tsv`, `voice_atlas.tsv`, the four editable files under `texts\` (`zh.tsv`, `ja.tsv`, `en.tsv`, `ko.tsv`) and `Scripts\main.lua`.
4. Start the game normally. Subtitles appear automatically near the bottom of the game's monitor when the player character speaks. No hotkey is needed.

**Open the mod's settings and voice atlas**

There is **no in-game hotkey or in-game button** for this mod. The interface is a separate desktop window:

1. In File Explorer, open the installed mod folder:

   ```text
   <game>\SilverPalace\Binaries\Win64\ue4ss\Mods\VoiceSubtitle
   ```

2. Double-click **`settings.exe`**. The Subtitle Settings window opens on the desktop; the game can stay running. If you installed or updated while the game was already running, fully exit and restart the game once so it loads the new `vsub.dll`, `overlay.exe` and subtitle tables. After that, saving style, position or language changes updates the in-game overlay without restarting.
3. Use the window:
   - **Voices** (the top row of four switches) chooses which voice packs show subtitles: CHS, JPN, ENG, KOR. More than one may be enabled.
   - **Text lang** (the second row) chooses the subtitle text language: ZH, JA, EN, KO. Chinese uses the reviewed transcription; Japanese, English and Korean prefer official game text, with unofficial fan auxiliary translations for rows where the official text is missing. Voice switches and subtitle text language are independent.
   - **Language** (the third row) changes the settings window's own display language. The four buttons are always written as 中文 / 日本語 / English / 한국어, and selecting one redraws the window immediately.
   - The five sliders on the right adjust text size, outline, background dim, horizontal position and vertical position; the left pane previews the result. Click **Save & apply** at the bottom right to write the settings and apply them to the game. **Reset** restores the defaults; **Close** asks whether to close or minimize.
   - Click **Voice Atlas** at the bottom left to browse all collected lines. Use the **Atlas text** buttons at the top to switch between ZH / JA / EN / KO text; click a character card to see its categories and lines. The footer states that Chinese is a reviewed AI transcription, Japanese, English and Korean prefer official game text, and the 137 rows without official text use unofficial auxiliary translations by the fan team. The **Edit file** button at the bottom first opens a notice and four language buttons, then opens the chosen file in Notepad from the `texts` folder. Chinese is in `texts\zh.tsv` (the reviewed listening version); Japanese, English and Korean are `texts\ja.tsv`, `texts\en.tsv`, `texts\ko.tsv` (818 official rows plus 137 auxiliary rows each). The notice recommends reporting mistakes to the author for a shared fix so future updates will not conflict with local edits; if you edit without reporting, back up the file and reapply your changes after future updates. Save and reopen the game to reload in-game subtitles; reopen the voice atlas to pick up your changes. Each file uses stable four-digit line IDs.
   - Each time the settings window opens, it checks GitHub in the background for a newer release. When the latest published version is newer than the local one, the bottom left shows a notice such as `Update available · v1.0.1` and an **Open download page** button. Clicking it only opens the release page in your browser; it never downloads, extracts or replaces files automatically. If the version is current, older, or the check fails or is offline, no notice appears and everything else works as usual.
4. To uninstall, close the game and run `uninstall.ps1` as described below. For troubleshooting, start with `vsub_status.txt` in the installed mod folder.

![字幕样式预览：屏幕下方的白色文字，带细描边和柔和阴影，没有背景框](docs/preview.png)

## 功能

- 一份字幕表同时支持日语、中文、英语、韩语配音，显示探索闲聊、待机问候、骑乘语音、战斗喊话与战斗台词等可识别的语音。字幕显示语言与配音语言相互独立，例如开着英配语音，也可以把字幕文字选为中文、日文、英文或韩文。
- 字幕显示语言为单选：中文始终使用项目维护的听译校订版；日、英、韩优先使用游戏官方本地化文本，取自官方四语语音表的同一条目，按语音事件与实际录音编号对齐。四种配音各有 955 条映射记录，其中各有 818 条能对上官方文本，另外 137 条没有官方对应文本，使用汉化组提供的日、英、韩辅助译文补齐；这些辅助译文不是游戏官方文本，图鉴底部会明确说明。
- 字幕跟随实际播放的录音编号匹配，游戏里切换配音语言后不需要改 mod 设置。四种语言默认全部开启，也可以在设置里关闭暂时不想看字幕的配音语言。
- 语音有多个候选时，只显示引擎确认正在播放的那一条录音对应文本。
- 默认显示在游戏所在显示器的下方中央，白字、细描边、柔和阴影，不画底框，不抢焦点、不挡鼠标。
- 自带可读性、语言与位置设置：第一行四个独立开关控制「哪些配音语言显示字幕」，第二行「字幕语言」单选控制「字幕显示成哪种语言」，第三行固定标为「Language」，用「中文 / 日本語 / English / 한국어」四个自称按钮选择设置小窗自己的显示语言；字幕字号、文字描边粗细、背景暗化程度、水平位置、距底部高度都能在小窗里调整并预览。
- 设置小窗内置只读的「语音图鉴」：列出实际收录的 19 位同行者，以及分为女声、男声两组的主角侦探；点进任一角色可按七类语音浏览全部已收录台词，重复的同一句只显示一次。图鉴支持中、日、英、韩四种文本显示，顶部的「图鉴文本」按钮可随时切换。
- 图鉴底部提供「修改字幕文件」按钮。点击后先显示提示与「中文 / 日本語 / English / 한국어」四个语言按钮，再用系统记事本打开所选语言自己的文本文件：`texts\zh.tsv` 为听译校订版，`texts\ja.tsv`、`texts\en.tsv`、`texts\ko.tsv` 为日、英、韩文本。提示会建议把发现的错句与正确写法整理成报告发给作者统一修改，避免后续更新与本地改动冲突；若自行修改不上报，应先备份文本文件，下次更新后自行重新填回。文件均用稳定的四位行号；保存后重新开启游戏生效，重新打开图鉴即读取刚改好的文本。所有文本均可直接由用户修改；`zh` 对应所有配音的中文听译显示与图鉴中文，其他文件对应各自显示语言与图鉴文本。
- 设置保存后，已经运行的字幕层会在约 0.2 秒内实时换样式和位置，不用重启游戏；字幕层保持鼠标穿透。
- 打开设置小窗时会检查更新；其余运行过程不联网、不上传数据。检查只读取本仓库 GitHub Release 的公开版本标签，不携带账号、配置或遥测；离线、超时或接口异常时静默忽略。设置小窗只内嵌一张游戏实机截图和一张未虚化的角色插画作界面背景，不包含游戏音频、模型、字体或可执行文件本体。
- 更新提示只负责告知与打开 Release 页面，不自动下载或覆盖本地 mod；版本比较按 `主.次.修订` 数字进行，当前构建标识为 `v1.0.0`，只有线上标签更大时才提示。检查在每次设置小窗启动时后台执行一次，关闭设置窗即停止，不常驻、不启动额外进程。

`voice_map.tsv` 只保存运行映射，共 3820 条「行号 + 语音语言 + 事件 + 实际录音 + 显示时长」，覆盖 19 位同行者与主角侦探的女声、男声两组声线，共 21 个角色语音编号组：日语、中文、英语、韩语各 955 条。四种语音包共用同一套 Wwise 事件编号和 Sound 对象编号，只是每种语言的录音文件编号不同。实际可显示范围取决于每条语音能否被引擎确认。

字幕文字与映射分开存放。`texts\zh.tsv` 共 955 行，是项目维护的听译校订文本，也是所有中文显示的唯一来源；`texts\ja.tsv`、`texts\en.tsv`、`texts\ko.tsv` 各 955 行，其中各 818 行是取自游戏官方本地化表的官方文本，另外各 137 行是没有官方文本的条目，使用汉化组提供的辅助译文（非官方文本）补全。辅助译文的行号列在对应日、英、韩文件开头；它们用于帮助理解语音，不应被当作游戏的官方译文转发。四份文本使用同一组四位行号，第一行是 `0001`，与 `voice_map.tsv` 的行号一一对应。运行时按当前显示语言取该行号在对应文件里的文本；如果用户把某行留空或删除，缺失行仍回退中文听译。显示时长与样式由映射和当前设置决定。中文听译以中配录音为基准整理，其他语言配音复用同一套中文听译作为中文字幕。

![SilverVoice 字幕设置小窗：清晰明亮的角色插画铺满整窗，右上依次是控制哪些配音出字幕的「语音字幕」一行、「字幕语言」中/日/英/韩单选一行，以及固定标为「Language」、按钮为「中文 / 日本語 / English / 한국어」的界面语言一行；左侧是标有「字幕预览」的游戏画面与实时字幕，右侧是文字样式与显示位置两组滑杆，底部是保存并应用按钮](docs/settings.png)

![界面与字幕都切到英文后的设置小窗：标题、选项与按钮显示英文，第一行四个配音开关仍全部开启，第二行「英」被选中，左侧预览显示对应的官方英文字幕](docs/display-language-en.png)

![界面语言切到日文后的设置小窗：标题、滑杆说明、提示和按钮都显示日文；第三行标签保持 Language，四个按钮仍以各自语言书写，其中「日本語」被选中；字幕语言仍单独选中英文，左侧预览保持官方英文字幕](docs/interface-language-ja.png)

![界面语言切到韩文后的设置小窗：标题、滑杆说明、提示和按钮都显示韩文；字幕语言保持中文，左侧预览显示中文听译示例](docs/interface-language-ko.png)

![检测到较新版本时的设置小窗：左下角保留橙点状态提示，显示「发现新版本 v1.0.1」和「打开下载页」按钮；图中版本号为本地模拟的更新提示示例](docs/update-available.png)

## 调整字幕样式与位置

运行 mod 文件夹里的 `settings.exe`。更新到当前版本时，如果游戏已经在运行，需要先完整退出并重开一次游戏加载新版 `overlay.exe`、`vsub.dll` 和 `texts`、`voice_map.tsv`；之后调整样式、语音字幕开关、字幕语言和位置都不需要重启。若要修改字幕文本，保存后在下次开启游戏时重新加载。

小窗左侧以指定的游戏画面参考图作底，右上角标着「字幕预览」，字幕仍由与游戏内相同的渲染器绘制。预览框是 16:9，字号、水平位置和距底部比例都按游戏屏幕到预览框的同一比例换算，所以拖动位置滑杆时看到的位置就是实机里的位置。整个窗口的背景是未经虚化的角色插画，只做了尺寸适配与轻微提亮、调色；右侧奶白半透明面板和标题都压在它上面，背景的色彩、线条与人物轮廓始终清晰可见。

标题栏右侧的控件分三行。第一行「语音字幕」有「中配 / 日配 / 英配 / 韩配」四个独立开关：金色实心表示开启该配音的语音字幕，浅色磨砂表示关闭，可以同时开启多种配音。第二行「字幕语言」有「中 / 日 / 英 / 韩」四个单选项：金色实心是当前选中的字幕显示语言，同一时间只有一个；它不改变上方哪些配音出字幕，只决定出字幕时显示哪种文字。默认选中「中」。第三行标签固定为英文「Language」，有「中文 / 日本語 / English / 한국어」四个按钮，每个按钮都用该语言自己的名称书写，不随界面语言改变；金色实心表示当前选中的界面语言。它只改变设置小窗的标题、说明、按钮、状态提示和确认框，四个位置各自独立，默认选中「中文」。点选界面语言后小窗立即重绘，当前未保存的样式、字幕语言与界面语言选择都会保留；点「保存并应用」把界面语言写入 `settings.ini` 的 `ui_lang=zh/ja/en/ko`，下次启动仍使用该语言。预览随字幕显示语言变化，不受界面语言影响：中文示例仍是「真话与谎言，善意与伪饰……如今，我不会再被其所困。」；日、英、韩示例取灰姑娘同一句问候的官方文本，与语音字幕里实际对应条目的官方文本同源。三行设置都是未保存修改，点「保存并应用」生效。下方五条滑杆分别是：

| 项目 | 范围 | 默认 | 说明 |
| --- | --- | --- | --- |
| 字幕字号 | 70%–200%，每档 5% | 100% | 相对当前显示器上的原生字幕字号缩放，长句会自动换行 |
| 文字描边 | 0 / 1 / 2 | 1 | 0 为关闭；1 为接近原生字幕的细描边和柔和阴影；2 为加粗描边，更适合明亮背景 |
| 背景暗化 | 0%–100%，每档 5% | 0% | 在文字后面加一块半透明深色圆角底板，数值越高越暗；不会遮住整行或整屏 |
| 水平位置 | 0%–100%，每档 1% | 50% | 字幕中心在游戏屏幕上的横向位置。50% 居中，越小越靠左，越大越靠右 |
| 垂直位置（距底部） | 0%–90%，每档 0.5% | 12.5% | 字幕下边缘离游戏屏幕底部的距离占屏幕高度的比例。数值越大字幕越高 |

调整滑杆、切换语音字幕开关或单选项「字幕语言」时，只有预览先变；点「保存并应用」才会写入 mod 文件夹里的 `settings.ini`（字幕语言键为 `display_lang=zh/ja/en/ko`）并更新游戏内字幕。界面语言的选择立即用于小窗本身，保存后写入 `ui_lang=zh/ja/en/ko`。核心约 0.5 秒内重新读取语言设置，下一条显示的字幕就会采用新的显示语言；当前已经显示的一行不会被中途替换。 「恢复默认」把五项样式位置恢复成上表默认值，重新开启四种语言字幕，把字幕语言与界面语言都恢复为「中」，仍需保存才会生效。点「关闭」时若有未保存改动，会按当前界面语言询问是否保存；保存后关闭会直接退出设置小窗。

字幕不会被拖出屏幕：靠近左右边缘或顶部时，整块字幕会自动收在游戏所在显示器内。因为字幕层要穿透鼠标点击，游戏里不能直接用鼠标拖动；位置请在小窗里用滑杆调整。

这些设置只作用于 SilverVoice 自己叠加的探索、待机、骑乘和战斗字幕，不会改动游戏原生剧情字幕，也不修改游戏资源文件。设置只存在本地 `settings.ini` 纯文本里，更新 mod 时安装脚本会保留它。

### 语音图鉴

![语音图鉴列表：明亮背景上列出 19 位同行者与主角侦探的两组声线，顶部「图鉴文本」有中/日/英/韩四个按钮，每张卡片显示职业、独立台词句数和进入箭头](docs/voice-atlas.png)

点小窗底部左侧的「语音图鉴」进入。列表分为「同行者」与「主角侦探」两节：19 位同行者按游戏角色编号排列，主角侦探的女声、男声是同一人的两组声线，不额外算成两名角色。点任意角色打开详情，左侧可选择探索闲聊、探索互动、探索骑乘、探索收获、战斗开场与胜利、战斗技能、战斗受伤与退场七类语音；右侧逐句显示收录的台词。角色只收录当前字幕表里实际存在的语音，不展示菜单试听或剧情对白。

图鉴收录四种语言的文本，并用列表和详情页顶部的「图鉴文本」按钮切换显示文本。每次打开图鉴时默认跟随当前界面语言；进入后可独立点选「中 / 日 / 英 / 韩」，改变图鉴内显示的角色名、职业、语音分类、右侧条数与浏览提示以及台词文本；窗口标题、按钮与底部操作提示仍跟随界面语言。切换图鉴文本不改变设置里的界面语言或字幕语言，也不影响游戏内字幕。中文显示项目维护的听译校订版；日、英、韩优先显示来自游戏官方本地化文本的对应条目，955 条映射记录中各有 818 条有官方文本，其余 137 条没有官方文本的条目使用汉化组的辅助译文补齐，属于非官方文本。两位主角侦探的 110 条记录以及 9 位同行者的 27 条战斗语音都没有官方日、英、韩文本，均使用这套辅助译文。角色名、职业、分类与台词按每条语音的事件与实际录音对齐。日、英、韩文本与字幕显示用的文本同源。官方文本的语言质量以游戏原文为准，辅助译文仅供参考。

同一位角色同一类里，多个录音变体共用同一句台词时只列一次；角色卡片标出独立台词句数，角色详情同时标出映射记录条数与独立台词句数。这里要分清三种口径：每种配音各有 955 条映射记录（事件、实际录音和稳定行号的对应关系），不等于 955 句台词，也不等于 955 个独立音频文件；把每位角色按中文去重后的独立台词相加是 701 句，跨角色再去重后是 670 句；日配的 955 条映射对应 706 个不同的 wem 媒体编号。界面列表不再显示容易误解的「955 条语音」，详情把 955 这个量级的行数称为「语音记录」。列表只展示有文本的台词，不包含没有文本的喊声、菜单试听或剧情对白。英文、韩文等拉丁或谚文长句会按单词边界自动换行，日文长句按字换行。详情超过一屏时可用鼠标滚轮、方向键、Page Up / Page Down、Home / End 浏览；左右方向键切换分类，Backspace、Esc 或右上角「返回角色」回列表。图鉴用同目录的 `voice_atlas.tsv` 获取角色与分类信息，每次打开或切换文本时都从同目录的 `texts\zh.tsv`、`texts\ja.tsv`、`texts\en.tsv`、`texts\ko.tsv` 按固定行号读取最新台词；如果用户把某行留空，缺失时会回退中文。它不会写入文本或设置，也不会改变游戏内字幕。

图鉴页底部的中文说明写着：「中文字幕为AI听译校订；日、英、韩优先使用游戏官方文本，游戏官方文本缺失时使用汉化组的辅助译文，非官方文本。点右侧按钮选择要修改的语言文本；修改对应语音行并保存，重开游戏生效。」日、英、韩界面会显示同一含义的对应语言说明，并在「修改字幕文件」弹窗中保留备份提示。点旁边的「修改字幕文件」会先弹出说明窗口：建议把发现的错句与正确写法整理成报告发给作者统一修改，这样后续更新不会与本地修改起冲突；如果不上报、自行修改，请先备份对应文本文件，下次更新文本时自己再把改过的句子填回去。窗口下方有「中 / 日本語 / English / 한국어」四个语言按钮，选一种语言后记事本才会打开该语言自己的文件。

四种语言完全分开存放，都在 `texts` 文件夹里：`zh.tsv` 是项目听译校订版，供字幕语言为「中」时显示，也供图鉴选「中」；`ja.tsv`、`en.tsv`、`ko.tsv` 分别保存日、英、韩文本，各 955 行中 818 行来自游戏官方文本，另外 137 行使用汉化组的辅助译文（非官方文本）补齐，不再留空。四份文本和 `voice_map.tsv` 共用同一组稳定行号，每行包含行号、角色语音编号、语音分类、语言、原始事件编号、图鉴角色顺序和显示文本；改台词不用碰映射。图鉴每次打开或切换文本都会重新读取文件，所以保存后重新打开图鉴就能看到改动；游戏内字幕在下次开启游戏时重新读取。四国文本都允许直接编辑，不再有「官方文本只读、不跟随修改」的限制。

![语音图鉴中文角色详情：顶部「图鉴文本」选中「中」，左侧为库拉蒂的七类语音，右侧为探索闲聊听译台词，底部是听译说明与修改字幕文件按钮](docs/voice-atlas-detail.png)

![语音图鉴日文详情：保持中文界面，顶部「图鉴文本」单独切到「日」，库拉蒂的日文条目有官方文本；底部说明写明官方文本缺失时使用汉化组的辅助译文，非官方文本](docs/voice-atlas-ja.png)

![语音图鉴英文详情：顶部「图鉴文本」选中「英」，角色名、职业、分类与有官方译文的台词显示英文官方文本，长句按单词边界换行；底部保留非官方辅助译文说明](docs/voice-atlas-en.png)

![语音图鉴韩文详情：顶部「图鉴文本」选中「韩」，角色名、职业、分类与有官方译文的台词显示韩文官方文本，长句自动换行；底部保留非官方辅助译文说明](docs/voice-atlas-ko.png)

![语音图鉴日文辅助译文示例：主角侦探女声没有官方日文文本，图鉴的日文显示使用汉化组辅助译文，底部说明明确写出这是非官方文本](docs/voice-atlas-auxiliary-ja.png)

## 目前的状态与已知限制

- 开发环境为 Windows 11 x64、简体中文界面，代码以 Windows 10/11 x64 为目标，但本版只在 Windows 11 上完成实机验证。四种语音的映射已按 1.0.0.20 语音包完成离线核对。中文听译文本以中配录音为基准整理，其他语言配音复用同一套中文听译，不保证与各配音的每个字一一对应。官方日、英、韩文本来自游戏自身的四语语音表；各配音 955 条映射记录中 818 条成功对齐官方文本，137 条没有官方记录，改用汉化组的辅助译文（非官方文本）补齐。辅助译文由汉化组整理，不是游戏官方本地化，图鉴底部会明确标注。官方文本与语音的实际一致性以游戏原文为准。实机覆盖情况以打开字幕过的语音为准。游戏版本更新后，事件编号或录音编号可能变化，需要更新映射与文本。
- 只显示引擎明确报告「正在播放哪条录音」或「确认正在发声」的语音。引擎始终不返回播放信息的语音不会显示；宁可漏一条，也不猜一句不该出现的台词。
- 不包含剧情过场、菜单语音试听、其他角色剧情对白；游戏原生已有的字幕保持原样。
- 默认样式模仿原生白色正文字幕，不显示黄色说话人名字。字幕表不含可靠的显示名，强行添加可能叫错人。可读性滑杆只调节字号、描边和背景暗化，不改变这一点。
- 更新检查依赖 GitHub Releases 的最新发布标签，离线、被网络环境拦截或发布页不可达时不会提示；它不会自动更新，后续版本发布后仍需手动下载新包并按安装步骤覆盖。如果点「打开下载页」时系统没有可用的默认浏览器，会弹窗提示，设置不受影响。
- mod 通过 UE4SS 在游戏进程内加载原生 DLL，并只给 Wwise `PostEvent` 的位置查询标志加位，不修改游戏原始资源文件；安装脚本只新增 mod 目录并在 `mods.txt` 登记加载项。它仍可能与游戏更新或反作弊策略冲突，使用风险自担；请先备份存档与 `mods.txt`。

## 环境要求

- Windows 10/11 x64。
- 已安装并能正常加载 mod 的 UE4SS。**本仓库不包含 UE4SS**，请按你所使用的游戏客户端说明安装。
- 游戏语音语言设为「日语」「中文」「英语」或「韩语」。使用对应语言的语音前，请先在游戏内下载完该语音包；如果只需要某些配音的语音字幕，可以在设置小窗关闭其他配音的开关。字幕显示语言由 mod 自己选择，不要求把游戏文本语言改成特定语言。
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

   正确位置下应直接看到 `vsub.dll`、`overlay.exe`、`settings.exe`、`voice_map.tsv`、`voice_atlas.tsv`、`texts\zh.tsv`、`texts\ja.tsv`、`texts\en.tsv`、`texts\ko.tsv` 和 `Scripts\main.lua`。`settings.ini` 在你第一次保存设置后才会生成。

2. 用文本编辑器打开 `...\ue4ss\Mods\mods.txt`，确保有一行：

   ```text
   VoiceSubtitle : 1
   ```

3. 启动游戏，在设置中确认语音语言是「日语」「中文」「英语」或「韩语」。无需额外快捷键，语音开始时字幕自动出现。想改字号、描边、背景暗化、位置，单独关闭某个配音的字幕，或改字幕显示成中、日、英、韩哪种文字，双击 mod 文件夹里的 `settings.exe`。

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
| `vsub_status.txt` | 核心版本、语音映射条数、各语言文本非空行数、当前显示语言、hook 状态、overlay 进程号、已显示数量 |
| `vsub_captures.txt` | 每条已显示的字幕：时间、事件编号、录音编号、时长、文本 |
| `vsub_trace.txt` | 等待超时仍未确认的候选；不代表一定有声音 |
| `vsub_engine.txt`、`vsub_hookdiag.txt` | 引擎查询与 hook 诊断详情 |

字幕样式、配音字幕开关和字幕显示语言保存在 mod 文件夹里的 `settings.ini`，可用文本编辑器查看或删除它恢复默认。各项超出范围的值会自动收回到允许的边界。若手工改动了正在运行的 mod 的 `settings.ini`，核心会重新读取已保存设置；设置小窗里尚未保存的改动不影响游戏。

没有任何字幕时，先看 `vsub_status.txt`：`hooks_ok=4`、`overlay_pid` 非零、`overlay_err=0` 说明两部分都加载了；再看 `entries=` 是否为 3820、`text_rows=zh:955,ja:955,en:955,ko:955`（`foreign_rows=` 是日、英、韩三个文件非空行合计数，含官方文本与辅助译文，正常为 2865；核心版本标识为 v17），以及 `voice_lang_mask=` 是否包含当前配音语言（日配 1、中配 2、英配 4、韩配 8，全开为 15）。`display_lang=` 表示当前显示语言（日配文本 1、中配文本 2、英配文本 4、韩配文本 8）。`captures=` 会随着你听到并看到语音字幕而增加。

想反馈问题时，请附上游戏版本、当前使用的配音语言，以及 `vsub_status.txt` 和 `vsub_captures.txt` 的相关片段。日志可能包含屏幕上的台词文本，上传前请自行查看。

## 从源码构建

需要 MinGW-w64（含 `gcc.exe`、`g++.exe` 与 `windres.exe`）。仓库已带预编译好的 `mod\VoiceSubtitle`，普通使用者不需要构建。两张界面图片已生成并放在 `assets\`，构建时作为资源嵌入可执行文件；要替换图片可先安装 Pillow 再运行 `tools\make-ui-assets.py`。

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1 -GccBin "C:\mingw64\bin"
```

输出在 `build\out\VoiceSubtitle`。`overlay.exe` 使用 `-static` 静态链接，同一个可执行文件复制一份命名为 `settings.exe`；文件名是 `settings.exe` 时打开设置小窗，由资源管理器启动时用这个入口。

仓库结构：

```text
mod/VoiceSubtitle/      可直接安装的 mod 文件夹
  Scripts/main.lua      UE4SS Lua 入口，加载原生核心
  vsub.dll              进程内语音识别、字幕表匹配、共享内存发布
  overlay.exe           GDI+ 透明置顶字幕层，读取 settings.ini
  settings.exe          与 overlay.exe 相同的可执行文件，双击打开可读性与位置设置小窗
  settings.ini          保存设置后生成：配音字幕开关、display_lang、字号、描边、背景暗化、水平位置、距底部高度
  voice_map.tsv         运行映射：行号、语音语言、事件编号、实际录音编号、显示时长
  voice_atlas.tsv       语音图鉴角色/分类元数据（台词由 texts 文件夹提供）
  texts/                四国可编辑文本，固定行号与 voice_map.tsv 一一对应
    zh.tsv              听译校订版：955 行，中文显示与图鉴中文文本
    ja.tsv              日文文本：818 行官方文本 + 137 行汉化组辅助译文（非官方）
    en.tsv              英文文本：818 行官方文本 + 137 行汉化组辅助译文（非官方）
    ko.tsv              韩文文本：818 行官方文本 + 137 行汉化组辅助译文（非官方）
src/                    C / C++ 源码
assets/                 设置界面的背景与实机预览图（会嵌入 exe）
tools/make-ui-assets.py 重新生成两张界面图片（可选）
ui_assets.rc            把界面图片编译为 Windows 资源的清单
install.ps1             安装/更新
uninstall.ps1           卸载
build.ps1               构建
third_party/minhook/    MinHook 内联 hook 库（BSD-2-Clause）
docs/preview.png        样式预览图
docs/settings.png       设置小窗截图
docs/display-language-en.png  字幕语言切到英文后的设置小窗截图
docs/voice-atlas.png    语音图鉴列表截图
docs/voice-atlas-detail.png  语音图鉴中文详情与四国文本修改入口截图
docs/edit-dialog.png    修改字幕文件前的说明与四语言选择弹窗截图
```

这些文件都是 UTF-8、制表符分隔文本。`#` 开头为注释，第一行非注释是列名。`voice_map.tsv` 的数据行依次为 `line_id`、`lang`、`event_id`、`media_id(wem)`、`display_ms`；`lang` 为 `ja`、`zh`、`en`、`ko`，同一事件可对应多条录音，各占一行。`lang` 决定这条记录属于哪一种配音，而不是显示哪种语言。共 3820 行，四语言各 955 条。

`texts/zh.tsv` 的数据行依次为 `line_id`、`char_voice`、`category`、`lang`、`event_id`、`atlas_order`、`text`，955 行全部是项目听译校订的中文。`ja.tsv`、`en.tsv`、`ko.tsv` 使用同样结构，各有 955 行，其中 818 行的 `text` 来自对应语言的官方文本，137 行来自汉化组的辅助译文（非官方文本，文件开头列出这些行号）。`line_id` 是四位零填充的稳定行号，语音内容不擅自改号。`char_voice`/`category` 用于图鉴分组，`lang` 与 `event_id` 保留来源信息。新版运行时只读取 `voice_map.tsv` 与 `texts/` 四份文本，早期的合并表 `subs.tsv` 与 `subs_official.tsv` 已被取代并移除，不再随安装包分发。以上映射与官方文本由游戏资源离线整理，辅助译文由项目维护者整理，仓库不包含游戏音频、模型、字体或解包工具。

## 许可与声明

- mod 源代码采用 MIT License，见 [LICENSE](LICENSE)。
- `third_party/minhook` 采用 BSD-2-Clause，见其 `LICENSE.txt`。UE4SS 是独立项目，不随本仓库分发。
- `texts/zh.tsv` 是项目维护者对照语音录音整理、校订的听译文本，不是游戏内置本地化。`texts/ja.tsv`、`texts/en.tsv`、`texts/ko.tsv` 中非空的中文以外文本是游戏官方本地化文本，为对应配音显示字幕与图鉴而收录，权利归原权利人所有。角色名称、语音等仍归原权利方。文本只为字幕显示、图鉴浏览与无障碍用途提供，不属于 MIT 许可范围。设置界面内嵌两张截图素材，其中包含用户提供的背景插画与游戏实机画面；仓库不含游戏音频、模型或游戏本体。详见 [DATA-NOTICE.md](DATA-NOTICE.md)。
- 《白银之城》及所有相关名称、文本归其权利人所有。本项目是非官方的粉丝 mod，与原开发/发行方无关。
