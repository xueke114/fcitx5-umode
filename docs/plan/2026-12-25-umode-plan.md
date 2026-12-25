# fcitx5 U模式插件（umode）实施方案

- 状态：**已确认并实施**（2026-12-25；后续变更以 README/源码为准）
- 日期：2026-12-25
- 项目目录：`~/Workspace/fcitx5-umode`
- 目标环境：Linux Mint 22.3（Ubuntu 24.04 noble 系），fcitx5 5.1.7，fcitx5-chinese-addons 5.1.3，当前输入法为 fcitx5 拼音（`~/.config/fcitx5/profile` 中 `DefaultIM=pinyin`）

---

## 1. 背景与现状

用户现有 fcitx5 拼音（fcitx5-chinese-addons）已经自带两项**非 u 模式**的能力：

1. **拆字**：`pinyin.conf` 中 `ChaiziEnabled=True` 已开启，直接输入部件拼音（如 `shuishuishui` → 淼）可出字；数据为内置 `chaizi.dict`，约 1.2 万字。
2. **笔画**：直接输入 `h/s/p/n/z`（横/竖/撇/捺/折）时，拼音引擎通过 `pinyinhelper` 的 `py_stroke.mb` 在普通拼音候选末尾附加最多 3 个笔画匹配字，带容错。

它们不是搜狗式 U 模式：没有 `u` 前缀入口、没有独立候选列表、没有操作提示、拆字数据覆盖有限。

本插件要做的是**独立、无侵入的 fcitx5 addon**：在 fcitx5 拼音激活且当前无预编辑时按 `u` 进入 U 模式，接管后续按键，用专门的候选列表完成拆字/笔画查字并提交。

## 2. 已确认需求（用户拍板）

| 项目       | 决定                                                                                             |
| ---------- | ------------------------------------------------------------------------------------------------ |
| 功能范围   | **拆字 + 笔画**（不做混合输入、不做 IDS 结构符 `+ ^ *` 等）                                      |
| 触发方式   | **固定 `u` 触发**：仅当前输入法为 fcitx5 拼音且无正在进行的预编辑时生效                          |
| 候选交互   | **跟随 fcitx5 拼音/全局习惯**（见 §4 交互规格）                                                  |
| 提示与配置 | **基础提示 + 启用开关**：候选栏上方/下方显示模式提示，候选只显示汉字；fcitx5-configtool 中可开关 |
| 拆字输入   | 部件全拼（如 `umu'mu` / `umumu` → 林；`umumuxin` / `uxiangxin` → 想；`ushuishuishui` → 淼）      |
| 笔画输入   | `h` 横、`s` 竖、`p` 撇、`n` 捺/点、`z` 折（如 `uhspn` → 木）                                     |

## 3. 非目标（本轮不做）

- 不修改/不 fork fcitx5-chinese-addons、libime 或系统包；不替换系统 `libpinyin.so`。
- 不支持双拼（`shuangpin`）等其他输入法下的 `u` 触发（`u` 仅在条目名称为 `pinyin` 时生效；后续如需要可扩展）。
- 不支持部件+笔画混输、结构符语法、光标移动编辑（Home/End/左右）等高级编辑。
- 不做手机端/Android、不做传统 fcitx4。
- 不改动拼音引擎自身配置（`ChaiziEnabled`、`FilterByStroke` 等保持原样）。

## 4. 交互规格

### 4.1 触发条件（PreInputMethod 阶段）

同时满足以下条件时，按下的 `u`（无 Ctrl/Alt/Super 修饰、非 release）被插件消费并进入 U 模式：

1. 插件配置 `Enabled=True`（默认 true）。
2. `instance->inputMethodEntry(ic)->name() == "pinyin"`（即 fcitx5 拼音；keyboard-cn、双拼等不触发）。
3. 当前无正在进行的拼音预编辑：
   `ic->inputPanel().preedit().empty() && ic->inputPanel().clientPreedit().empty()`。
   - 已核对 fcitx5 拼音源码：`PreeditMode=Composing pinyin`（用户当前配置）时 `clientPreedit` 非空；`No`/`Commit preview` 时 `panel preedit` 非空。因此该判据覆盖三种模式。
4. 按下的键为普通小写 `u`（带修饰符不触发）。

不满足时插件不消费按键，完全交给拼音引擎，正常输入不受影响。

### 4.2 进入后的状态与显示

- 状态：`active_`（是否在 U 模式）、`buffer_`（`u` 之后用户输入的字符，允许 `a-z` 和分隔符 `'`）。
- 预编辑（preedit）：`u` + `buffer_`；光标在末尾；沿用 fcitx5 的 client preedit 能力判断（有 `CapabilityFlag::Preedit` 时设置 `clientPreedit`，否则设置 `preedit`，格式 Underline，参考 quickphrase 模块）。
- 候选栏：
  - `auxUp`：`U模式`；输入后显示 `U模式：拆字` 或 `U模式：笔画`。
  - `auxDown`：
    - 空 buffer：`部件拼音（如 shuishui）或笔画（h横 s竖 p撇 n捺 z折）`
    - 拆字模式：`拆字：输入部件拼音，可用 ' 分隔`
    - 笔画模式：`笔画：h横 s竖 p撇 n捺 z折`
  - 候选列表：`CommonCandidateList`，每页候选数取 fcitx5 全局 `DefaultPageSize`（当前用户为 5）；候选文字仅汉字；标签使用默认数字选择键（1–9、0）。
  - 候选总数上限 `kMaxCandidates = 500`（防止极端前缀匹配卡顿）。
  - 无匹配时：仍显示预编辑和提示，候选列表为空，可继续输入或退格修改。

### 4.3 查询解析与匹配

- 去除 `'` 后得到 `query`；`query` 为空时无候选。
- **模式判定**：`query` 全部字符都属于 `{h,s,p,n,z}` → **笔画模式**；否则 → **拆字模式**（`query` 只可能是 `a-z`，因为其他字符不被接受）。该判定无歧义：合法拼音音节不会只由 `h/s/p/n/z` 构成。
- **拆字模式**：
  - 数据键：`key` 为部件拼音直接拼接（无分隔符、无音调、`ü→v`），如 `mumu`、`shuishuishui`、`xiangxin`、`mumuxin`。
  - 匹配：`key == query` 的**精确匹配**排在前面；`key` 以 `query` 开头的**前缀匹配**排在后面；组内按候选排名（§5.3）升序；去重；截断到 500。
  - 例：`umumu` → 林（精确）、森（精确? 森 key 可能是 `musen`/`mumumu`，按实际数据）、想（前缀 `mumuxin`）等；`umu` → 所有以 `mu` 开头的拆字候选。
- **笔画模式**：
  - 笔画序列：`1→h 2→s 3→p 4→n 5→z`。
  - 匹配：字符笔画序列以 `query` 为前缀；**总笔画数 == query 长度**的完整匹配排在前面，其后是更长序列的前缀匹配；组内按候选排名升序；截断到 500。
  - 例：`uhspn` → 木 在最前；`uhs` → 所有横竖开头的字按排名排序。
- 候选输入被提交（选择后）：提交该汉字，退出 U 模式，清空面板并刷新 preedit/UI。

### 4.4 按键处理（U 模式激活时，PreInputMethod 阶段）

激活时插件先拦截按键（`keyEvent.filter()`，参考 quickphrase/unicode 模块），再按以下规则处理（release 事件只拦截不处理）：

| 按键                                                                   | 行为                                                                       |
| ---------------------------------------------------------------------- | -------------------------------------------------------------------------- |
| 数字键 1–9、0（无修饰）                                                | 选择当前页对应候选（超界忽略）；提交并退出                                 |
| 空格                                                                   | 候选非空时提交当前高亮候选（默认第 1 个）；候选为空时忽略（不提交 `u`）    |
| 回车 / KP_Enter                                                        | 候选非空时同空格提交当前高亮候选；候选为空时退出 U 模式                    |
| 上 / 下（`globalConfig().defaultPrevPage()` / `defaultNextPage()`）    | 翻页（无上一页/下一页时按 quickphrase 同样逻辑吞掉）                       |
| Shift+Tab / Tab（`defaultPrevCandidate()` / `defaultNextCandidate()`） | 移动候选高亮（`CursorMovableCandidateList`），空格/回车提交高亮项          |
| 退格 BackSpace                                                         | 删除 `buffer_` 最后一个字符并刷新；删空后**退出 U 模式**（与需求确认一致） |
| Esc                                                                    | 退出 U 模式，清空面板，不提交                                              |
| `a-z`（无修饰）                                                        | 追加到 `buffer_`（仅小写；Shift 大写字母视为带修饰，按“其他组合键”处理）   |
| `'`（无修饰）                                                          | 追加到 `buffer_`（仅显示用，查询时忽略）                                   |
| 带 Ctrl/Alt/Super 的组合键                                             | 先退出 U 模式，再**放行**给应用/拼音引擎（不拦截复制粘贴等快捷键）         |
| 其他按键（标点、其他数字、方向键左右、Home/End、功能键等）             | 吞掉并忽略（不改变状态）                                                   |

鼠标点击候选：`CandidateWord::select()` 回调中提交并退出 U 模式（与数字选择共用 `commitCandidate()`）。

### 4.5 状态清理

监听并重置（`inputPanel().reset(); updatePreedit(); updateUserInterface(InputPanel)`）：

- `EventType::InputContextReset`
- `EventType::InputContextFocusOut`
- `EventType::InputContextSwitchInputMethod`

状态存放：`InputContextProperty`（通过 `FactoryFor<UModeState>` 注册 `umodeState`），随 InputContext 生命周期自动销毁。

## 5. 数据方案

### 5.1 来源与授权

| 数据            | 来源                                                                                                                 | 版本/固定              | 授权                |
| --------------- | -------------------------------------------------------------------------------------------------------------------- | ---------------------- | ------------------- |
| 拆字结构（IDS） | `cjkvi/cjkvi-ids` 的 `ids.txt`（基于 CHISE IDS）                                                                     | 固定 commit + sha256   | GPLv2（CHISE 条款） |
| 部件读音        | Unicode `Unihan.zip` 的 `Unihan_Readings.txt`（`kMandarin`、`kHanyuPinlu`、`kHanyuPinyin`、`kXHC1983`、`kTGHZ2013`） | 固定 URL 版本 + sha256 | Unicode License     |
| 笔画序列（1–5） | `takushun-wu/han-ideographs-stroke-order` 的 `order.tsv`                                                             | 固定 commit + sha256   | CC0-1.0             |
| 笔画数/排名辅助 | 同上 Unihan（`kTotalStrokes`）+ Python GB2312 编码分桶                                                               | —                      | —                   |

- 项目整体授权：**GPL-2.0-or-later**（兼容 GPLv2 数据）；`NOTICE.md` 记录上述来源与授权；`data/README.md` 记录生成命令、源版本与统计数字。
- 生成脚本只使用标准库，下载 URL 写死为官方 GitHub/Unicode 地址；不写死本机代理/路径，需要代理时由运行环境通过 `HTTPS_PROXY` 提供。

### 5.2 拆字数据生成规则（`scripts/gen_data.py`）

1. 解析 `ids.txt`：只保留目标字为 CJK 统一表意文字的行；解析 IDC（U+2FF0–U+2FFB）二叉结构；包含占位符 `？`、圈码 ①②…、笔画字符（U+31C0–U+31EF）、PUA 引用等的不可用子树标记为无效。
2. 读音归一化：先处理 `ü/ǖǘǚǜ → v`，再 NFD 去除音调符号并转小写；同一部件取多个现代读音（优先 `kHanyuPinlu`（按词频顺序）与 `kMandarin`，补充 `kXHC1983`/`kTGHZ2013` 前 2 个读音；`kHanyuPinyin` 仅作缺失时兜底），每部件最多 3 个读音，避免组合爆炸。
3. 常见部首/偏旁别名表（写在脚本中，可维护）：如 `氵→shui`、`扌→shou`、`艹→cao`、`亻→ren`、`辶→zou`、`阝→fu/yi`、`钅→jin`、`饣→shi`、`纟→si`、`讠→yan`、`忄→xin`、`灬→huo`、`宀→bao/mian`、`疒→chuang`、`廴→yin`、`彳→chi`、`彡→shan`、`冫→bing`、`冖→mi`、`匚→fang`、`厶→si`、`廾→gong`、`彐→ji`、`屮→che`、`幺→yao`、`广→guang`、`攵→fan/pu`、`夂→zhi`、`癶→bo`、`牜→niu`、`犭→quan`、`礻→shi`、`衤→yi`、`罒→wang/si`、`耂→lao`、`虍→hu`、`覀→ya`、`⺮→zhu`、`爫→zhua/zhao` 等（与 Unihan 读音取并集）。
4. 每个目标字生成两组键：
   - **直接部件**：把根节点的二叉结构展开成“可读音部件序列”，如 想→`相,心`（`xiangxin`）、靐→`雷,雷,雷`（`leileilei`）、龘→`龍,龖`（`longda`）。
   - **完全拆分**：把一个部件继续按其 IDS 展开，直到叶子不可再拆或无有效读音（如 想→`木,目,心` = `mumuxin`；淼→`水,水,水` = `shuishuishui`；龘→`龍,龍,龍` = `longlonglong`；含占位符/笔画分解的子树保留原部件）。
   - 若某组出现无读音部件（如 龍 的 IDS 含 ⑦），该组丢弃；同一字生成的键去重；每字最多保留 32 个键（防止多音字组合爆炸）。
5. 输出：`key → 按排名排序的字列表`；再按 key 字节序排序成 `data/chaizi.tsv`。预计覆盖约 8 万+ 汉字（含扩展 A/B 区，以脚本输出统计为准）。

### 5.3 笔画数据生成与候选排名

- `order.tsv`：保留目标字为 CJK 统一表意文字、笔画序列仅含 1–5 且长度等于笔画数的行；`1→h,2→s,3→p,4→n,5→z`；输出 `data/strokes.tsv`（约 2.9 万字：基本区约 2.1 万 + 扩展 A 约 0.66 万 + 扩展 B 部分 + 部首，以实际统计为准）。
- 候选全局排名 `data/ranks.tsv`（字符 → 整数 rank，越小越优先）：
  1. GB2312 一级汉字（按 GB2312 码位顺序）
  2. GB2312 二级汉字
  3. 其余基本区（U+4E00–U+9FFF，按码位）
  4. 扩展 A 区（按码位）
  5. 扩展 B 及以后/兼容区（按码位）
  - 如需更细粒度，后续可在生成脚本中替换为公开词频表；本轮不引入额外依赖。

### 5.4 运行时数据文件与加载

- 安装到 `~/.local/share/fcitx5/umode/`：`chaizi.tsv`、`strokes.tsv`、`ranks.tsv`（TSV，UTF-8，`#` 注释行，脚本生成时附头注释说明）。
- 通过 `StandardPath::open(StandardPath::Type::PkgData, "umode/...")` 读取（用户目录优先，也兼容系统级安装）。
- **懒加载**：首次进入 U 模式时加载（可放后台线程/`std::async` 并等待；实现阶段实测加载耗时，目标 <300ms；若超预期再在构建时预生成二分索引）。之后常驻内存：
  - `chaizi`/`strokes`：按 key 排序的条目数组，查询用 `lower_bound` 取前缀区间再按 rank 合并排序；
  - `ranks`：`unordered_map<uint32_t,int>`。
- 加载失败（文件缺失/损坏）：记录 warning 日志，不进入 U 模式（不吞按键，不影响拼音正常使用）。

## 6. 代码架构

沿用 fcitx5 官方 `quickphrase`/`unicode` 模块的“独立模式”写法（官方文档明确支持：PreInputMethod 阶段处理按键）：

- 新 addon，唯一名 `umode`，库 `libumode.so`，`Category=Module`，`OnDemand=False`（启动即加载，用户无需在配置里额外启用模块），`Configurable=True`。
- 不声明对 `pinyin` 的强依赖（避免加载顺序问题），仅通过 `instance->inputMethodEntry(ic)->name()` 判断当前输入法；测试环境加载 pinyin 即可。
- 配置 `UModeConfig`（`FCITX_CONFIGURATION`）：`Enabled`（bool，默认 true，显示名“启用 U 模式”）；读写 `conf/umode.conf`，实现 `reloadConfig()/setConfig()/getConfig()`，在 fcitx5-configtool 的附加组件页面可见。

### 6.1 文件结构

```text
fcitx5-umode/
├── AGENTS.md                     # 实施完成后写：薄路由 + 构建/测试/安装命令 + 关键坑
├── README.md                     # 用户安装、使用、配置说明
├── LICENSE                       # GPL-2.0-or-later
├── NOTICE.md                     # 数据来源与授权
├── .gitattributes / .gitignore   # 新仓库规范（text eol=lf 等）
├── CMakeLists.txt
├── src/
│   ├── umode.h / umode.cpp       # addon：配置、事件监听、状态、按键、UI
│   └── lookup.h / lookup.cpp     # 纯 C++ 数据加载 + 查询匹配（不依赖 UI，可单测）
├── data/
│   ├── README.md                 # 生成方式、来源版本、统计数字
│   ├── chaizi.tsv / strokes.tsv / ranks.tsv / meta.json
├── assets/addon/umode.conf.in    # addon 描述模板（Library 用占位符）
├── scripts/
│   ├── gen_data.py               # uv PEP723 + uv.lock（仅标准库），固定源与 sha256
│   ├── install.sh / uninstall.sh # 用户级安装/卸载（不需要 sudo）
│   └── e2e_test.sh               # 隔离环境端到端测试入口（如需 Xvfb）
├── tests/
│   ├── test_lookup.cpp           # 单测：数据加载/模式判定/精确与前缀排序/分隔符/上限/无匹配
│   └── test_integration.cpp      # 可选：in-process fcitx5 Instance + testfrontend 集成测试
└── docs/plan/2026-12-25-umode-plan.md
```

### 6.2 关键实现要点

- 构造时 `instance_->inputContextManager().registerProperty("umodeState", &factory_)`；保存 `eventHandlers_`。
- 事件处理器：
  1. `InputContextKeyEvent` / `PreInputMethod`：触发判定 + U 模式按键处理（见 §4）。
  2. `InputContextReset` / `InputContextFocusOut` / `InputContextSwitchInputMethod`：`Default` 阶段，`state->active_` 则 `reset(ic)`。
- `UModeCandidateWord : CandidateWord` 持有 addon 指针与提交字符串，`select(ic)` 调用 `addon->commitCandidate(ic, text)`。
- 日志使用 `FCITX_DEBUG()/FCITX_WARN()`，失败路径不抛异常。
- 所有源码文件头写中文介绍注释（职责、不直观约束及理由）；关键函数写注释。

## 7. 构建、安装与卸载（用户级，无需 sudo）

- 构建依赖（需用户自行 `sudo apt install`）：
  - `libfcitx5core-dev`（自动带 `libfcitx5config-dev`、`libfcitx5utils-dev`）：Fcitx5 头文件与 CMake 包；
  - `fcitx5-modules-dev`：`testfrontend_public.h` + Fcitx5Module CMake 配置，用于集成测试；
  - 已具备：`cmake`、`g++`、`pkg-config`。
- CMake：C++17；`find_package(Fcitx5Core REQUIRED)`；目标：
  - `umode`（MODULE，输出 `libumode.so`，链接 `Fcitx5::Core`）；
  - `umode_core`（静态库：`lookup.cpp`，供插件与测试共用）；
  - `test_lookup`（CTest，无需 X/显示；通过 `UMODE_DATA_DIR` 指向 `data/` 或安装数据目录）。
- `install.sh` 行为（不自动杀/重启用户 fcitx5）：
  1. `cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j`
  2. 安装文件布局（全部在 `$HOME` 下，路径可被 `--prefix` 覆盖，默认 `$HOME/.local`）：
     - `$PREFIX/lib/fcitx5/libumode.so`
     - `$PREFIX/share/fcitx5/addon/umode.conf`（由模板生成，`Library=$PREFIX/lib/fcitx5/libumode` 绝对路径；原因：fcitx5 的 `StandardPath::Type::Addon` 默认只搜索系统 addon 目录，绝对库路径可让用户级 addon 被正常加载）
     - `$PREFIX/share/fcitx5/umode/{chaizi,strokes,ranks}.tsv`
  3. 打印后续提示：运行 `fcitx5-remote -r` 或重启 fcitx5 / 重新登录后生效；卸载用 `scripts/uninstall.sh` 删除上述文件（保留用户配置，或提供 `--purge` 删除 `umode.conf`）。
- 仓库内不写死 `/home/lenovo`、代理地址等本机专属信息；模板使用占位符，由安装脚本在运行时替换。

## 8. 测试与验收

### 8.1 单元测试（自动，无需显示）

- 拆字：`mumu`→林；`shuishuishui`→淼；`xiangxin` 与 `mumuxin`→想；`leileilei`→靐；`longlonglong`→龘；含 `'` 的查询结果与去掉 `'` 相同；前缀匹配排序（精确在前）；无匹配返回空；候选数 ≤500。
- 笔画：`hspn` → 木 排在最前；`hs` 前缀匹配非空且按排名；模式判定（`hs` 笔画、`shui` 拆字）；无匹配空。
- 数据完整性：所有行格式合法；`ranks.tsv` 覆盖数据中所有字；重复键合并。

### 8.2 集成测试（自动，隔离环境）

- 优先用 in-process 方式（参考 fcitx5 源码 `test/testquickphrase.cpp`）：测试可执行文件链接 `Fcitx5::Core`，设置临时 `XDG_CONFIG_HOME`/`XDG_DATA_HOME`/`FCITX_ADDON_DIRS`/`FCITX_DATA_DIRS`（不读用户真实配置），`Instance(argv)` 以 `--disable=all --enable=umode,pinyin,testim,testfrontend,testui` 启动，配置分组为拼音 + 键盘，通过系统已有的 `libtestfrontend.so`（`fcitx5-modules-dev` 提供头文件）+ `pushCommitExpectation` 验证：
  - `u` + `hspn` + 空格/数字 → 提交“木”；
  - `u` + `mumu` + 1 → 提交“林”；
  - `u` + `shuishuishui` + 空格 → “淼”；
  - `u` + `xiangxin` / `mumuxin` → “想”；
  - 背格删除、Esc 取消、候选翻页/高亮移动；
  - 不干扰正常拼音：输入 `shui` 后提交“水/谁”等；输入 `nu` 正常（正在拼写时按 `u` 不触发 U 模式）；
  - 非拼音输入法（keyboard-cn）按 `u` 不触发；
  - 插件 `Enabled=false` 时 `u` 不触发；
  - 提交后后续按键回到拼音正常处理。
- 若 in-process 环境受系统 addon 配置/加载顺序限制导致不稳定，则改用 **Xvfb + 隔离 XDG/DBus 的独立 fcitx5 实例 + 临时 GUI 输入框 + xdotool** 脚本验证（不动用户当前 `DISPLAY=:0` 的 fcitx5）；测试进程结束清理干净。最终验收以能稳定运行的一种为准，并在 `scripts/` 记录。

### 8.3 人工验收（用户真实环境）

实现/自动化测试通过后，由用户自行重载 fcitx5（或授权我执行重载）后在常用应用中验证：

1. 拼音下按 `u` 出现“U模式”预编辑与提示；输入 `umumu` 出现“林”等候选，数字/空格上屏。
2. 输入 `uhspn` 出现“木”候选；`uhs` 出现横竖开头字并可按 Down 翻页。
3. `ushuishuishui` → 淼；`uxiangxin`、`umumuxin` → 想。
4. Esc、Backspace 删空退出、切换窗口/输入法后状态清空。
5. 正常拼音输入（如 `shui`、`nv`、`xian`）与快捷键不受影响；在 keyboard-cn 下按 `u` 不触发。
6. fcitx5 日志无本插件 error/warning；首次按 `u` 加载延迟可接受、后续无卡顿。
7. fcitx5-configtool 附加组件页能看到“U模式”并可开关；关闭后 `u` 恢复原行为。

## 9. 风险与限制

1. **拼音预编辑判据**：依赖 `preedit()`/`clientPreedit()` 均为空判断“未在拼写”；已核对源码三种 PreeditMode，集成测试覆盖；若未来 fcitx5-chinese-addons 改动预编辑策略需回归。
2. **全局按键监听**：作为独立 addon 在 PreInputMethod 阶段拦截按键，U 模式激活时会吞掉未识别按键；已定规则 Esc/退格/组合键可退出，组合键（Ctrl/Alt/Super）放行。
3. **数据质量**：CHISE IDS 对部分生僻字分解到笔画/占位符，脚本按规则丢弃无效组或保留原部件；常见部首依赖别名表；排名采用 GB2312 分桶（非严格词频），可能有个别候选顺序不理想，后续可替换词频表。
4. **笔画覆盖**：`order.tsv` 仅约 2.9 万字（基本区 + 扩展 A 基本完整，扩展 B 仅少量）；扩展 B 极生僻字请用拆字模式。不采用授权不明的更大数据集（如 CNMan/UnicodeCJK-WuBi）。
5. **ABI/升级**：插件针对 fcitx5 5.1.7 / 5.1.x 源码编译；系统升级 fcitx5 后如 ABI 变化需重新执行 `install.sh`（用户级覆盖，不碰系统文件）。
6. **配置页生效**：开关切换后立即读取（reloadConfig），无需重启。
7. **数据加载耗时**：懒加载可能在首次按 `u` 时增加几十至数百毫秒；实现时测量并优化索引格式，测试覆盖加载失败降级（不吞键）。

## 10. 实施步骤与里程碑

1. **M1 项目骨架与数据**：初始化 git 仓库（`.gitattributes` 行尾规范等）、数据生成脚本 + 源固定校验、生成 `data/*`、数据统计与授权文档、`lookup` 模块与单元测试通过。
2. **M2 插件核心**：`umode` addon（配置、事件监听、状态机、按键、UI、候选 Word）、CMake 构建、`install.sh`/`uninstall.sh`；本地构建无 warning。
3. **M3 集成验证**：集成测试（in-process 或隔离 Xvfb）；验证与真实拼音引擎共存、正常拼音不受影响、禁用开关、边界按键；记录测试结果。
4. **M4 文档与交付**：README、AGENTS.md（薄路由）、NOTICE、data/README；按提交规则提交（先经 `precommit-check`）；由用户重启/重载 fcitx5 做人工验收后收尾。

## 11. 提交与协作约束

- 遵循全局 AGENTS：提交前 `precommit-check`；原子化提交、主题拆分；提交信息 `fix(模块): 一句话` / `feat(模块): ...`（按改动类型）；新仓库带 `.gitattributes`（`* text=auto eol=lf`）。
- 不自动重启/替换用户当前正在使用的 fcitx5；测试一律使用隔离环境或 Xvfb。
- 代码文件头中文说明注释、必要函数注释齐全；细节写入源码注释/README/docs，不堆进 AGENTS.md。
- 构建依赖安装由用户自行执行（`libfcitx5core-dev`、`fcitx5-modules-dev`）。

---

## 用户评审确认

- [x] 用户已阅读并同意上述交互规格、数据来源/授权、非目标与风险
- 2026-12-25 确认并冻结，已按本文档完成实施；后续需求另建 plan。
