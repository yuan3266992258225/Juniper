# Oksa · 前端语言

Oksa 是 Juniper Grove 的独立图形前端语言，源文件扩展名为 `.oksa`。它用芬兰语词汇“织屏”：`kudos` 定义一块画布，`värit` 定义调色板，`anna` 定义可在布局中参与运算的绑定，`säie` 定义一层像素矩形组件及其属性。Oksa 程序求值后得到一棵场景节点树，由专用的 C 图形浏览器逐像素绘制。

Oksa 有自己的词法器、递归下降语法器、表达式 AST、值模型、求值器和错误格式，不借用 Juniper 的解析器，也不把界面转写成网页或样式文件。通用计算和 JSON 变换由 [Juniper 后端语言](../后端语言/README.md) 负责，两者在“场景树”处交接。

## 目录

```text
前端语言/
├── README.md                    本文件
├── 文档/
│   └── 语法规则.md             完整 EBNF、值、运算、错误与组件绘制规则
├── 解释器/
│   ├── oksa                     独立可执行程序（检查与求值 Oksa）
│   └── C语言版/
│       ├── oksa_main.c           独立程序入口
│       ├── oksa.c / oksa.h       词法器、语法器、AST、求值器与 check 命令
│       ├── common.c / common.h   通用字节缓冲、UTF-8、错误与文件读取
│       └── embedded.c / .h       内嵌的默认界面源
├── 浏览器/
│   ├── README.md                浏览器使用、架构与源码说明
│   ├── Info.plist               应用包清单
│   ├── 预览.png                 自绘浏览器默认帧
│   ├── JuniperGrove.app/        双击打开的原生应用包
│   └── C语言版/
│       ├── browser.c / .h        命令行、按键状态机与场景绘制
│       ├── ui.c / ui.h           示例目录、界面状态与界面摘要
│       └── gfx.c / gfx.h         RGBA 帧缓冲、CoreGraphics/CoreText、PPM 与 AppKit 事件循环
└── 示例/
    ├── juniper_grove.oksa        默认 Juniper Grove 界面（15 层、17 色、1020×700）
    └── kokeilu.oksa              替代配色和标题的完整界面
```

## 快速开始

在仓库根目录先运行 `make`。随后可以用独立程序检查 Oksa 源码：

```sh
前端语言/解释器/oksa check
前端语言/解释器/oksa check 前端语言/示例/kokeilu.oksa
```

输出示例：

```text
Oksa front end OK · 15 layers · 17 palette colours · 1020×700 px
screen: lehto · graphical pixels · Oksa checks its own lexer, parser and evaluator
```

集成入口 `后端语言/解释器/juniper` 也提供同样的 `oksa check`、窗口浏览器与离屏渲染：

```sh
后端语言/解释器/juniper oksa check 前端语言/示例/kokeilu.oksa
open 前端语言/浏览器/JuniperGrove.app
后端语言/解释器/juniper render --out frame.ppm --frontend 前端语言/示例/kokeilu.oksa --width 1180 --height 760
```

不带 `--frontend` 时使用编入二进制的默认界面 `juniper_grove.oksa`；带 `--frontend` 时按给定路径读取 `.oksa` 文件。

## 一个 Oksa 程序

```oksa
kudos "kokeilu" 480 × 240 [
  tausta = #10130d
  väri = #e8e4d5
] {
  värit {
    paperi = #fffdf5
    salvia = #4f6645
    muste = #23271f
  }

  anna reunus = 18
  anna leveys = 100% - 8%
  anna ylä = 72

  säie pinta (reunus, ylä, leveys, 132) [
    tausta = @paperi
    pyöristys = 12
  ]
  säie teksti (reunus + 24, ylä + 20, leveys, 24) [
    teksti = "Oksa 织出一张像素场景"
    koko = 17
    väri = @muste
    lihavoitu = tosi
  ]
  säie teksti (reunus + 24, ylä + 58, leveys, 24) [
    teksti = "kudos · värit · anna · säie"
    koko = 12
    väri = @salvia
  ]
}
```

把这段源码保存为 `.oksa` 文件后即可用 `oksa check` 验证结构，或用 `juniper render --out frame.ppm --frontend FILE.oksa --width 480 --height 240` 渲染成像素帧。

核心规则一览：

- 词法：`#` 在不是合法六位颜色时是行注释；颜色为 `#rrggbb`；数字可带小数和紧邻的 `%`；`×` 是画布尺寸分隔符；字符串可跨行，支持 `\" \\ \/ \n \t \r \b \f \uXXXX`。
- 语法：`kudos` 行 → 根属性 `[...]` → `{ värit / anna / säie }`；`säie kind (x, y, w, h) [属性...] { 子 säie... }`；逗号和分号只是布局字符。
- 值：数字、百分比、字符串、颜色、`@调色板引用`、词。`+ - * /` 与一元 `+ -` 是全部算术；无比较、逻辑、条件和用户函数。
- 属性：几何属性 `sarake`、`rivi`、`leveys`、`korkeus` 接受数字或百分比；颜色属性为 `tausta`、`väri`、`reunaväri`；组件词汇见 [语法规则](文档/语法规则.md)。
- 错误：统一为 `Oksa error [line N]: ...`；`oksa check` 成功退出 0，解析/求值/读文件失败退出 1，参数或子命令错误退出 2。

## 学习路径

1. 阅读 [语法规则](文档/语法规则.md) 第 1–4 节，理解画布、调色板、绑定、层和六种值。
2. 对照第 5 节的错误模型与运算符表，修改并检查 [juniper_grove.oksa](示例/juniper_grove.oksa) 或 [kokeilu.oksa](示例/kokeilu.oksa)，观察行号诊断。
3. 阅读第 6 节组件绘制词汇，再进入 [浏览器说明](浏览器/README.md) 了解场景树如何被逐像素绘制；运行 `juniper render --out frame.ppm` 可以离线查看结果。
4. 用 Oksa 写出自己的 `kudos` 界面，并用 `juniper browser --frontend YOUR_FILE.oksa` 在窗口中查看。

## 边界

- 默认界面与独立检查器的默认场景都编入 C 二进制；`--frontend` 才读取外部 `.oksa` 文件。
- 浏览器用 C11 直接管理 RGBA 帧缓冲和场景渲染，通过系统框架显示原生窗口；没有网页引擎、WebView 或其它运行时。
- 独立检查器 `前端语言/解释器/oksa` 只使用 C 标准库和 POSIX 文件读取，可在类 Unix 环境中单独编译和使用；集成程序、`render` 与窗口则依赖 macOS 图形框架。
- 完整组件和属性、求值顺序、重复键规则、颜色/注释边界见 [语法规则](文档/语法规则.md)。
