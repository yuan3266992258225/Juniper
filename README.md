# Juniper 与 Oksa

这是一个双语言项目：**Juniper** 是后端通用编程语言，**Oksa** 是它独立的前端界面语言。两者各有自己的词法、语法、求值器、文档和示例，不把对方当作方言或库来解析。

两门语言都用 **C11** 实现。解释器、命令行、HTTP 服务、Oksa 检查器和专用图形浏览器全部编译为原生程序；界面由程序自己绘制后交给 macOS 的 `NSWindow` 显示，不使用网页、WebView 或任何宿主语言来运行语言功能。

## 目录

```text
.
├── README.md                         项目总览与构建入口
├── LICENSE                           MIT 许可证
├── Makefile                          两门语言及浏览器的 C11 构建
├── 后端语言/                         Juniper · 通用后端编程语言
│   ├── README.md                    语言介绍与学习入口
│   ├── 文档/
│   │   ├── 语言规范.md              从词法到求值的完整教学规范
│   │   └── 使用手册.md              命令行、HTTP 与实现架构
│   ├── 解释器/
│   │   ├── juniper                   可执行程序
│   │   └── C语言版/                  C11 源码
│   └── 示例/                         六个可运行程序与数据文件
└── 前端语言/                         Oksa · 独立图形前端语言
    ├── README.md                    语言介绍与学习入口
    ├── 文档/
    │   └── 语法规则.md             完整 EBNF、值系统、求值与组件规则
    ├── 解释器/
    │   ├── oksa                      可执行程序（检查与求值 Oksa）
    │   └── C语言版/                  C11 源码
    ├── 浏览器/
    │   ├── README.md                 专用浏览器说明
    │   ├── Info.plist                应用包清单
    │   ├── 预览.png                  浏览器界面预览
    │   ├── JuniperGrove.app/         双击打开的原生应用包
    │   └── C语言版/                  绘图、界面状态与窗口事件源码
    └── 示例/                         两份完整的 Oksa 屏幕程序
```

## 两门语言

| | Juniper（后端语言） | Oksa（前端语言） |
|---|---|---|
| 用途 | 通用计算、JSON 变换、文件读取、HTTP 服务 | 描述并为 Juniper Grove 求值像素界面 |
| 值模型 | JSON 兼容值：null、布尔、数字、字符串、数组、对象 | 数字、百分比、字符串、颜色、调色板引用、词 |
| 能力 | 变量、分支、循环、递归函数、集合管道、内置函数 | 画布、调色板、算术绑定、组件层与属性表 |
| 典型源文件 | `.jnp` | `.oksa` |
| 可执行程序 | `后端语言/解释器/juniper` | `前端语言/解释器/oksa`、`前端语言/浏览器/JuniperGrove.app` |
| 规范 | [语言规范.md](后端语言/文档/语言规范.md) | [语法规则.md](前端语言/文档/语法规则.md) |

## 构建

要求：macOS 12 或更高版本、支持 C11 的 C 编译器和 `make`。图形部分链接系统自带的 Cocoa、CoreGraphics、CoreText 框架，不需要安装第三方库。

```sh
make
```

生成：

- `后端语言/解释器/juniper`：Juniper 解释器与集成命令行入口；
- `前端语言/解释器/oksa`：独立的 Oksa 检查、求值程序；
- `前端语言/浏览器/JuniperGrove.app`：可双击打开，也可由 `juniper browser` 启动的专用浏览器。

`make clean` 删除生成的程序和文件。编译器可用 `CC=clang` 等环境变量覆盖。

## 快速开始

以下命令在仓库根目录执行。

### 运行 Juniper 程序

```sh
后端语言/解释器/juniper run 后端语言/示例/suodatus_projektio.jnp
后端语言/解释器/juniper eval 'näytä { "ok": tosi, "n": 6 * 7 }'
```

带本地文件读取的示例需要在其数据所在目录运行：

```sh
cd 后端语言/示例
../../后端语言/解释器/juniper run laskuri_ja_tiedosto.jnp
```

### 检查与运行 Oksa 界面程序

```sh
前端语言/解释器/oksa check
前端语言/解释器/oksa check 前端语言/示例/kokeilu.oksa
```

### 打开专用浏览器

```sh
open 前端语言/浏览器/JuniperGrove.app
```

也可以复用解释器的图形命令：

```sh
后端语言/解释器/juniper browser
后端语言/解释器/juniper render --out frame.ppm --frontend 前端语言/示例/kokeilu.oksa --width 1180 --height 760
```

浏览器窗口用底部命令行操作：`suorita` 运行当前示例，`esimerkki N` 切换示例，`tyhjennä` 清空，`apua` 打开帮助，`muokkaa` 进入多行源码编辑，`lopeta` 退出。它的界面本身由 [juniper_grove.oksa](前端语言/示例/juniper_grove.oksa) 写成，由 Oksa 求值器转换为场景后由 C 渲染器逐像素绘制。

## 设计边界

- 两门语言的词法器、语法器、AST、值模型与求值器均为独立实现，互不调用对方的解析器。
- 浏览器使用浅层 C 接口调用系统 AppKit/CoreGraphics/CoreText，在 C 中管理帧缓冲、场景、状态机与事件；仓库中没有 `.m`/`.mm` 文件或其它语言的解释器源码。
- 默认界面、示例程序和数据都编译进或随应用包携带；没有外部包管理器、网络下载、网页引擎或宿主运行时。
- 完整规则分别见 [Juniper 语言规范](后端语言/文档/语言规范.md) 与 [Oksa 语法规则](前端语言/文档/语法规则.md)。

## 许可证

本项目采用 MIT 许可证，见 [LICENSE](LICENSE)。
