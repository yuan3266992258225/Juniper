# Juniper Grove 浏览器

Juniper Grove 是 Oksa 前端语言的专用原生浏览器，也是 Juniper 编程环境的图形窗口。它不加载网页：窗口中的每一块面板、每一行文字、每一个圆角和高亮，都来自 Oksa 场景树并由 C 写进 RGBA 帧缓冲，再作为 `NSImage` 显示在 `NSWindow`。

![Juniper Grove 默认帧](预览.png)

## 打开

在仓库根目录构建后，可以：

```sh
open 前端语言/浏览器/JuniperGrove.app
```

或在 Finder 中双击 `前端语言/浏览器/JuniperGrove.app`。也可以使用集成解释器：

```sh
后端语言/解释器/juniper browser
后端语言/解释器/juniper browser --example 3
后端语言/解释器/juniper browser --frontend 前端语言/示例/kokeilu.oksa
```

窗口是 1020×700 内容区，可用 `--width` / `--height` 指定不小于 320×240 的尺寸。窗口不提供拖拽缩放、鼠标点击或滚动条。

## 窗口内的交互

底部 `juniper>` 输入行接收键盘。可用命令：

| 命令 | 行为 |
|---|---|
| `suorita` | 运行当前源码并刷新输出 |
| `esimerkki N` | 载入并运行内嵌示例 1–6 |
| `tyhjennä`（或 `tyhjenna`） | 清空源、输出与选择 |
| `apua`（或 `?`） | 打开帮助覆盖层；Esc/Enter 关闭 |
| `muokkaa` | 进入多行编辑器；Esc 保存并运行 |
| `lopeta`（或 `poistu`） | 退出 |

编辑模式下 Enter 换行、Backspace 删除一个码位、Tab 插入两个空格。窗口只接键盘事件；工具栏是状态显示而非鼠标按钮。

### 按键脚本

`--keys TEXT` 可以用脚本重放按键，格式：`\n` Enter、`\b` Backspace、`\e` Esc、`\t` Tab、`\uXXXX` / `\u{XXXX}` Unicode 码位。

```sh
后端语言/解释器/juniper browser --keys 'esimerkki 3\nsuorita\n'
后端语言/解释器/juniper render --out frame.ppm --keys 'apua\n'
```

在窗口模式中，按键在窗口显示后转换成一串原生 `NSEvent` 并放入 AppKit 事件队列，由事件循环逐键解码；在 `render --out` 模式中，按键直接驱动同一状态机后绘出最终帧。环境变量 `JUNIPER_WINDOW_KEYS` 可在无命令行参数启动窗口时提供同一脚本，例如：

```sh
JUNIPER_WINDOW_KEYS='esimerkki 6\n' 前端语言/浏览器/JuniperGrove.app/Contents/MacOS/juniper-grove
```

## 场景与渲染

界面面板的位置、尺寸、配色、工具栏文案与状态栏文字都来自 [juniper_grove.oksa](../示例/juniper_grove.oksa) 和 [kokeilu.oksa](../示例/kokeilu.oksa)。C 代码只实现一套通用组件绘制词汇：

| kind | 绘制内容 |
|---|---|
| `pinta` | 可填充、可描边的圆角/直角矩形 |
| `teksti` | 单行文本，可粗体、右对齐或居中 |
| `palkki` | 竖线分隔的工具栏按钮行与首键状态灯 |
| `tilasto` | 右上角示例数/行数统计（运行时内容） |
| `koodi` | 源码面板：行号、语法高亮、溢出提示 |
| `tuloste` | 输出台：成功用浅绿文字，错误用莓红 |
| `esimerkit` | 示例网格、当前项高亮与首行简介 |
| `ohjeet` | 关键词与内置函数速查表 |
| `komento` | 命令输入行、提示符与光标 |
| `tila` | 底部状态栏、运行状态与右端提示 |

每个节点的矩形由 Oksa 的 `sarake`、`rivi`、`leveys`、`korkeus` 属性给出；缺省、百分比、调色板引用与颜色解析都在 C 渲染器中处理。`koodi` / `tuloste` / `esimerkit` / `ohjeet` / `komento` / `tila` 还会读取 Juniper 的运行时状态，所以静态 Oksa 布局与动态文本同时出现在一个帧里。未知组件 kind 不会崩溃，子节点仍会被绘制。

## 源码结构

`C语言版/` 只有 C11 源文件，没有 `.m`/`.mm` 文件：

| 文件 | 作用 |
|---|---|
| `gfx.c` / `gfx.h` | 自写 RGBA `Canvas`、CoreGraphics 圆角/线条、CoreText 字形、PPM 导出、`NSWindow` 事件循环和窗口按键解码 |
| `ui.c` / `ui.h` | 内嵌示例目录、运行/输出状态、默认 Oksa 文档与 `/api/ui` 摘要 |
| `browser.c` / `browser.h` | 命令行选项、芬兰语命令、编辑状态机、场景节点绘制和覆盖层 |

浏览器通过 C 的运行时调用与系统 Cocoa/CoreGraphics/CoreText 框架交互。界面完全由 C 直接绘制，没有网页引擎、WebView 或第三方 UI 库。

应用包内包含可执行文件、`Info.plist`、`tiedot.json` 及示例/界面源码副本。双击启动时程序把工作目录设为 `Contents/MacOS`，所以内嵌示例 6 的 `lue_tiedosto("tiedot.json")` 能直接读取包内数据。

## 构建与测试

仓库根目录 `make` 会同时重建解释器、独立 Oksa 检查器和浏览器应用包。应用采用临时签名（ad-hoc）；移动到另一台 Mac 后若系统提示来源限制，请在“隐私与安全性”中允许该本地应用，或用 `make` 在本机重新生成。

在没有图形会话的环境中，可以用无窗口渲染检查组件和状态机：

```sh
make
后端语言/解释器/juniper render --out /tmp/frame.ppm
file /tmp/frame.ppm
```
