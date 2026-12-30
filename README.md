# fcitx5-umode

为 fcitx5 拼音输入法提供搜狗风格 **U 模式** 的独立插件：在拼音状态下按 `u` 进入，用**部件拼音拆字**或**笔画（h(横)/s(竖)/p(撇)/n(捺)/z(折)）**查找并输入汉字（含扩展区生僻字）。拆字数据覆盖约 8.5 万汉字（含扩展 A/B 区），笔画数据覆盖约 2.9 万汉字。

## 安装

两种方式二选一，装到同一位置、效果相同。

### 方式一：预编译发布包（普通用户推荐）

到 [Releases](https://github.com/xueke114/fcitx5-umode/releases) 下载对应架构的压缩包（访问 GitHub 不便时可用 [Gitee 镜像](https://gitee.com/zheng-xueke/fcitx5-umode/releases)），解压后运行包内安装脚本即可。

```bash
tar xf fcitx5-umode-*-linux-x86_64.tar.gz
cd fcitx5-umode-*-linux-x86_64
./install.sh
```

运行前只需要系统已有 fcitx5 和 fcitx5 拼音。发布包在 Linux Mint 22.3 / Ubuntu 24.04（fcitx5 5.1.x，x86_64）上构建，其它发行版或 fcitx5 版本如加载失败，请改用下面的源码安装。

### 方式二：源码安装

需要先安装构建依赖：

```bash
sudo apt install libfcitx5core-dev fcitx5-modules-dev
```

- `libfcitx5core-dev`：Fcitx5 头文件与 CMake 配置（自动带 `libfcitx5config-dev`、`libfcitx5utils-dev`）。
- `fcitx5-modules-dev`：`testfrontend` 头文件与 CMake 接口，用于集成测试。

在仓库目录运行安装脚本（会先自动构建）：

```bash
git clone https://github.com/xueke114/fcitx5-umode.git
cd fcitx5-umode/scripts
bash install.sh
```

国内网络可将上面第一行换成 Gitee 镜像：`git clone https://gitee.com/zheng-xueke/fcitx5-umode.git`。

### 安装位置与生效（两种方式相同）

安装脚本把文件装到 `~/.local`（可用 `--prefix` 改前缀）：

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

在发布包解压目录运行 `./uninstall.sh`，或在源码目录运行 `scripts/uninstall.sh`；加上 `--purge` 会同时删除配置 `~/.config/fcitx5/conf/umode.conf`。卸载后同样重启 fcitx5 生效。

## 功能与交互

在输入法启用后，按`u`键进入模式

![](./screenshots/inface.png)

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
| `ucaoshu`          | 薮                       |

- 精确匹配（完整键相等）排在前面，其后是前缀匹配（如 `umu` 会列出所有以 `mu` 开头的拆字候选）。
- 多音部件（如 长 chang/zhang）与常见部首别名（氵 shui、扌 shou、辶 zou 等）已纳入数据。
- `ü` 按输入法习惯写作 `v`（如 好 = 女+子 → `unvzi`）。

### 笔画

`h` 横、`s` 竖、`p` 撇、`n` 捺/点、`z` 折，按笔顺输入：

| 输入    | 候选                                                    |
| ------- | ------------------------------------------------------- |
| `uhspn` | 木（完整匹配排最前）                                    |
| `uhs`   | 丁、十、丅…（2 画完整匹配在前，其后是横竖开头的更长字） |

### 配置

`fcitx5-configtool` → 附加组件（Add-ons）→ **U模式** → 可开关“启用 U 模式”。配置文件为 `~/.config/fcitx5/conf/umode.conf`（默认不存在时按 `Enabled=True` 处理）：

```ini
Enabled=True
```

## 构建与测试

```bash
sudo apt install libfcitx5core-dev fcitx5-modules-dev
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

## 与 fcitx5 自带能力的关系

fcitx5 拼音本身已有拆字和拼音能力：`ChaiziEnabled` 直接输入部件拼音拆字（约 1.2 万字），以及直接输入 `hspnz` 时在拼音候选末尾附加最多 3 个笔画匹配字。本插件提供的是显式 `u` 前缀的独立 U 模式：专门候选列表、提示、翻页/高亮选择，以及更广的拆字数据覆盖。两者互不冲突，可同时保留。

## 已知限制

- 仅在 fcitx5 拼音（`pinyin`）下触发；双拼等其他输入法不触发。
- 笔画数据对扩展 B 区极生僻字覆盖有限（约 593 字），此类字请用拆字模式。
- 候选排序按 GB2312 一级/二级/基本区/扩展 A/扩展 B+ 分桶，不是严格词频排序。
- 系统升级 fcitx5 后，需要重新运行 `scripts/install.sh`。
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
