# Juniper · 后端语言

Juniper（杜松）是一门以芬兰语关键字书写的通用编程语言。它把 JSON 当作唯一的运行时值模型，同时提供完整的命令式计算能力：变量、赋值、条件、循环、带参数与递归的用户函数、返回值、文本输出和 UTF-8 文件读取。路径查询与 `missä` / `valitse` / `kartta` 集合管道是语言内建的 JSON 变换方式，而不是全部语言。

Juniper 是后端语言。它的界面不在 `.jnp` 源码中描述，而由独立的 [Oksa 前端语言](../前端语言/README.md) 负责；两者只通过场景节点树交接。

## 目录

```text
后端语言/
├── README.md                    本文件
├── 文档/
│   ├── 语言规范.md              面向学习者的完整词法、语法、语义与示例
│   └── 使用手册.md              解释器命令、HTTP API、架构与边界
├── 解释器/
│   ├── juniper                  可执行程序（C11 原生二进制）
│   └── C语言版/                 全部 C11 源码
│       ├── common.c / common.h  通用缓冲、UTF-8、错误和文件读取
│       ├── value.c / value.h    JSON 值模型、序列化与 JSON 解析器
│       ├── frontend.c / .h      词法器、递归下降语法器与 AST
│       ├── backend.c / .h       作用域、求值器、控制流与内置函数
│       ├── server.c / server.h  手写 HTTP/1.1 服务
│       ├── embedded.c / .h      内嵌示例与默认 Oksa 界面
│       ├── main.c               命令行入口与模式分发
│       └── （另含与前端共享的 C 接口头文件）
└── 示例/
    ├── suodatus_projektio.jnp   过滤与投影
    ├── sisakkainen_kooste.jnp   嵌套聚合
    ├── taulukoiden_levitys.jnp  数组展开
    ├── json_raportti.jnp        JSON 解析与条件表达式
    ├── suomalainen_raportti.jnp ÄÖÅ 标识符
    ├── laskuri_ja_tiedosto.jnp  函数、递归、循环、文件读取
    └── tiedot.json              示例数据
```

## 快速开始

先在仓库根目录构建：

```sh
make
```

运行一个完整程序：

```sh
后端语言/解释器/juniper run 后端语言/示例/suodatus_projektio.jnp
```

```json
[
  {
    "name": "Ada",
    "age": 36,
    "first_tag": "math"
  },
  {
    "name": "Cara",
    "age": 27,
    "first_tag": "code"
  }
]
```

直接执行源码：

```sh
后端语言/解释器/juniper eval 'näytä { "ok": tosi, "n": 6 * 7 }'
```

```json
{
  "ok": true,
  "n": 42
}
```

带文件读取的示例需要在数据文件所在目录执行：

```sh
cd 后端语言/示例
../../后端语言/解释器/juniper run laskuri_ja_tiedosto.jnp
```

## 语言一览

```juniper
# 从 JSON 数组中过滤、投影并输出。
anna data = {
  "users": [
    {"name": "Ada", "age": 36, "tags": ["math", "code"]},
    {"name": "Bob", "age": 19, "tags": ["art"]},
    {"name": "Cara", "age": 27, "tags": ["code", "design"]}
  ]
}

anna aikuiset = data.users[*] missä age >= 21 valitse {
  name: name,
  age: age,
  first_tag: tags[0]
}

näytä aikuiset
```

- 值只有 `tyhjä`（空）、布尔、数字、字符串、数组、对象六类；对象保持插入顺序。
- 芬兰语关键字区分大小写：`anna`、`aseta`、`näytä`、`tulosta`、`missä`、`valitse`、`kartta`、`jos`、`niin`、`muuten`、`kun`、`funktio`、`palauta`、`tosi`、`epätosi`、`tyhjä`。
- 路径支持 `obj.field`、`arr[0]`、`obj["key"]`、`arr[*]` 展开，以及数组上的逐项字段读取 `arr.field`。
- `missä` 过滤，`valitse { ... }` 投影，`kartta` 逐项求值；管道可链式组合。
- 内置函数包括 `pituus`、`teksti`、`tyyppi`、`avaimet`、`arvot`、`sisältää`、`jäsennä`、`lue_tiedosto`、`summa`、`keskiarvo`、`pienin`、`suurin`。
- 语法器逐条识别语句；换行只是空白，分号是可选的空语句分隔符。
- 所有诊断统一为 `Juniper error [line N]: ...`，CLI 用退出码 `1` 表示语言或文件错误。

## 学习路径

1. 阅读 [语言规范](文档/语言规范.md) 的“第一个程序”和“词法”两节，建立关键字、字符串、数字与注释的准确认识。
2. 依次阅读“值与表达式”“语句与控制流”“集合管道”，边读边用 `juniper eval` 验证短程序。
3. 查看 [示例目录](示例/) 中六个程序，对照规范理解 JSON 路径、管道和函数；每个程序都可直接运行。
4. 需要命令行参数、HTTP 接口或维护解释器时阅读 [使用手册](文档/使用手册.md)。

## 实现说明

Juniper 的完整实现为 C11，零第三方 C 库依赖。JSON、AST、作用域、函数表、HTTP/1.1 服务、内嵌示例与 UTF-8 处理都由 `C语言版/` 内的源文件实现。图形窗口由前端语言文件夹中的专用浏览器提供，解释器通过 `browser` / `render` / `oksa` 子命令接入它。

可执行程序 `解释器/juniper` 是仓库的集成命令行入口，包含 Juniper 求值器、Oksa 求值器、浏览器命令和 HTTP 服务；Oksa 本身另有独立可执行程序 [前端语言/解释器/oksa](../前端语言/解释器/oksa)。
