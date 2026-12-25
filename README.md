# fcitx5-umode

为 fcitx5 拼音输入法提供搜狗风格 **U 模式** 的独立插件：在拼音状态下按 `u` 进入，用**部件拼音拆字**或**笔画（h/s/p/n/z）**查找并输入汉字（含扩展区生僻字）。

- 不修改、不替换系统 `fcitx5-chinese-addons` / `libpinyin.so`，作为独立 addon 在 `PreInputMethod` 阶段接管按键。
- 拆字数据覆盖约 8.2 万汉字（含扩展 A/B 区），笔画数据覆盖约 2.9 万汉字。
- 安装到用户目录，无需 sudo；卸载干净。

## 功能与交互

### 触发

仅在以下条件同时满足时，按 `u` 进入 U 模式：

1. 插件配置 `Enabled=True`（默认开启）；
2. 当前输入法为 fcitx5 拼音（条目名 `pinyin`，双拼等其他输入法不触发）；
3. 当前没有正在拼写的拼音（预编辑为空）。

不满足时按键完全交给拼音引擎，正常输入不受影响。

### 拆字（部件拼音）

进入 U 模式后直接输入部件全拼（可带 `'` 分隔符，查询时忽略）：

| 输入               | 候选                     |
| ------------------ | ------------------------ |
| `umumu` / `umu'mu` | 林、模、相…              |
| `ushuishuishui`    | 淼                       |
| `uxiangxin`        | 想（直接部件：相+心）    |
| `umumuxin`         | 想（完全拆分：木+目+心） |
| `uleileilei`       | 靐                       |
| `ulonglonglong`    | 龘                       |
| `umumaomuxin`      | 懋（木+矛+木+心）        |
| `ucaoshu`          | 薮（艹+数；第 6 个候选） |

- 精确匹配（完整键相等）排在前面，其后是前缀匹配（如 `umu` 会列出所有以 `mu` 开头的拆字候选）。
- 多音部件（如 长 chang/zhang）与常见部首别名（氵 shui、扌 shou、辶 zou 等）已纳入数据。
- `ü` 按输入法习惯写作 `v`（如 好 = 女+子 → `unvzi`）。

### 笔画

`h` 横、`s` 竖、`p` 撇、`n` 捺/点、`z` 折，按笔顺输入：

| 输入    | 候选                                                    |
| ------- | ------------------------------------------------------- |
| `uhspn` | 木（完整匹配排最前）                                    |
| `uhs`   | 丁、十、丅…（2 画完整匹配在前，其后是横竖开头的更长字） |

### 候选与按键

| 按键                                                                                                                  | 行为                                                                                          |
| --------------------------------------------------------------------------------------------------------------------- | --------------------------------------------------------------------------------------------- |
| 数字 `1`–`9`、`0`                                                                                                     | 选择当前页对应候选并提交                                                                      |
| 空格                                                                                                                  | 提交当前高亮候选（默认第一个）；无候选时忽略                                                  |
| 回车 / 小键盘回车                                                                                                     | 有候选时提交高亮候选；无候选时退出 U 模式                                                     |
| `-` / `=` / `+` 或 `Up` / `Down` / `Page_Up` / `Page_Down` / 小键盘 `KP_Up` / `KP_Down` / `KP_Add` / `KP_Subtract` 等 | 翻页（翻页键跟随拼音插件配置，并额外兼容 `+` 与小键盘 `+/-`）；鼠标点击候选窗翻页箭头也可翻页 |
| `Shift+Tab` / `Tab`（跟随拼音配置 `PrevCandidate` / `NextCandidate`）                                                 | 移动候选高亮                                                                                  |
| 退格                                                                                                                  | 删除一个字符；删空后退出 U 模式                                                               |
| `Esc`                                                                                                                 | 取消并退出 U 模式，不提交                                                                     |
| `a-z`、`'`                                                                                                            | 追加到输入缓冲                                                                                |
| 带 Ctrl/Alt/Super 的组合键                                                                                            | 退出 U 模式并放行给应用（不拦截复制粘贴等）                                                   |
| 其他按键                                                                                                              | 在 U 模式内吞掉并忽略                                                                         |

候选栏上方显示 `U模式` / `U模式：拆字` / `U模式：笔画`，下方显示操作提示；候选只显示汉字。**每页候选数与翻页/高亮按键跟随 fcitx5 拼音插件的配置**（拼音默认 `PageSize=7`、`NextPage` 含 `equal`/`Down`/`KP_Down` 等；读不到拼音配置时退回全局默认）。鼠标点击候选可提交，点击候选窗翻页箭头可翻页。

### 配置

`fcitx5-configtool` → 附加组件（Add-ons）→ **U模式** → 可开关“启用 U 模式”。配置文件为 `~/.config/fcitx5/conf/umode.conf`（默认不存在时按 `Enabled=True` 处理）：

```ini
Enabled=True
```

## 安装

### 预编译发布包（普通用户推荐）

到 [Releases](https://gitee.com/zheng-xueke/fcitx5-umode/releases) 下载对应架构的压缩包，解压后直接运行包内脚本即可，**不需要 sudo、cmake、编译器或任何 `-dev` 包**：

```bash
tar xf fcitx5-umode-*-linux-x86_64.tar.gz
cd fcitx5-umode-*-linux-x86_64
./install.sh
```

运行时只需要系统已有 fcitx5 和 fcitx5 拼音。发布包在 Linux Mint 22.3 / Ubuntu 24.04（fcitx5 5.1.x，x86_64）上构建，其它发行版或 fcitx5 版本如加载失败请改用源码安装。安装后同样需要重启 fcitx5（见下）。

### 从源码安装（需要构建依赖）

构建依赖（仅源码编译时需要）：

```bash
sudo apt install libfcitx5core-dev fcitx5-modules-dev
```

- `libfcitx5core-dev`：Fcitx5 头文件与 CMake 配置（自动带 `libfcitx5config-dev`、`libfcitx5utils-dev`）。
- `fcitx5-modules-dev`：`testfrontend` 头文件与 CMake 接口，用于集成测试。

### 安装到用户目录（源码）

```bash
cd /path/to/fcitx5-umode
scripts/install.sh
```

安装脚本会构建并安装到 `~/.local`（可用 `--prefix` 改前缀；两种安装方式最终文件布局相同）：

```text
~/.local/lib/fcitx5/libumode.so
~/.local/share/fcitx5/addon/umode.conf
~/.local/share/fcitx5/umode/{chaizi,strokes,ranks}.tsv
```

**安装后需重启 fcitx5 才会加载新 addon**（脚本不会自动重启）：

```bash
fcitx5-remote -e; sleep 0.5; fcitx5 -d
```

或注销重新登录桌面。重启不会丢失拼音用户词库。

### 卸载

```bash
scripts/uninstall.sh            # 保留 ~/.config/fcitx5/conf/umode.conf
scripts/uninstall.sh --purge    # 同时删除配置
```

预编译包解压目录内同样有 `uninstall.sh`，用法相同。

卸载后同样重启 fcitx5 生效。

## 构建与测试

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

打包预编译发布包（产物在 `dist/`，含 `.tar.gz` 与 `.sha256`）：

```bash
scripts/package_release.sh
```

- `test_lookup`：查询核心单元测试（数据加载、拆字/笔画匹配与排序、分隔符、上限、缺失降级），无需显示。
- `test_integration`：进程内集成测试。在 `build/testenv` 生成隔离 addon 配置与数据副本，通过 `setupTestingEnvironment` 隔离用户配置，启动 `fcitx::Instance`（`--disable=all --enable=umode,pinyin,punctuation,testfrontend`）并加载系统拼音引擎，用 `testfrontend` 模拟按键，覆盖拆字/笔画/数字选择/Tab 高亮/翻页/Esc/退格/失焦重置/正常拼音/禁用开关/非拼音输入法等场景。**不会触碰当前桌面上的 fcitx5。**

## 数据

运行期数据文件已随仓库提交（`data/*.tsv`），正常构建无需联网。重新生成：

```bash
uv run --locked scripts/gen_data.py
```

脚本固定数据源 URL 与 sha256，下载走标准 HTTPS（需要代理时由环境变量 `HTTPS_PROXY` 提供）。数据来源、授权与统计见 [`data/README.md`](data/README.md) 与 [`NOTICE.md`](NOTICE.md)。

## 与 fcitx5 自带能力的关系

fcitx5 拼音本身已有两项非 U 模式能力：`ChaiziEnabled` 直接输入部件拼音拆字（约 1.2 万字），以及直接输入 `hspnz` 时在拼音候选末尾附加最多 3 个笔画匹配字。本插件提供的是显式 `u` 前缀的独立 U 模式：专门候选列表、提示、翻页/高亮选择，以及更广的拆字数据覆盖。两者互不冲突，可同时保留。

## 已知限制

- 仅在 fcitx5 拼音（`pinyin`）下触发；双拼等其他输入法不触发。
- 笔画数据对扩展 B 区极生僻字覆盖有限（约 593 字），此类字请用拆字模式。
- 候选排序按 GB2312 一级/二级/基本区/扩展 A/扩展 B+ 分桶，不是严格词频排序。
- 系统升级 fcitx5 后如 ABI 变化，需要重新运行 `scripts/install.sh`。
- 不修改拼音引擎自身配置；U 模式内不支持左右方向键编辑缓冲（仅末尾追加/退格）。

## 目录结构

```text
fcitx5-umode/
├── AGENTS.md                  # 跨会话协作要点（薄路由）
├── CMakeLists.txt
├── LICENSE                    # GPL-2.0-or-later
├── NOTICE.md                  # 数据来源与授权
├── assets/addon/umode.conf.in # addon 描述模板
├── data/                      # 生成的运行期数据与说明
├── docs/plan/                 # 已冻结的实施方案
├── scripts/                   # 数据生成、安装/卸载脚本
├── src/                       # lookup 核心 + umode addon
└── tests/                     # 单元测试与集成测试
```

## 授权

项目代码与生成数据采用 **GPL-2.0-or-later**；第三方数据来源与授权见 `NOTICE.md`。
