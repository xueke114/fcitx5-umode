# data 目录说明

本目录存放 `scripts/gen_data.py` 生成的运行期数据文件，已随仓库提交，正常构建/安装无需联网。

## 文件

| 文件          | 说明                                                                                     |
| ------------- | ---------------------------------------------------------------------------------------- |
| `chaizi.tsv`  | 拆字索引：`部件全拼拼接键<TAB>按排名排序的候选汉字（UTF-8 连续拼接）`，按 key 字节序升序 |
| `strokes.tsv` | 笔画索引：`h横 s竖 p撇 n捺 z折 笔画串<TAB>按排名排序的候选汉字`，按 key 字节序升序       |
| `ranks.tsv`   | 全局候选排名：`汉字<TAB>rank`（越小越优先）                                              |
| `meta.json`   | 数据源 URL/sha256、生成统计与规则参数                                                    |

三个 TSV 文件以 `#` 开头的行为注释，运行期加载器（`src/lookup.cpp`）会跳过。

## 生成方式

```bash
# 首次或更新数据源后重新生成（脚本头部有 PEP723 元数据，依赖锁在 gen_data.py.lock）
uv run --locked scripts/gen_data.py

# 可选：指定数据源缓存目录（文件存在且 sha256 匹配时跳过下载）
uv run --locked scripts/gen_data.py --cache-dir .cache/data-sources
```

脚本固定数据源 URL 与 sha256，下载走标准 HTTPS；需要代理时通过环境变量 `HTTPS_PROXY` 提供（脚本不写死代理）。

## 当前数据统计（来自 `meta.json`）

- IDS 可解析条目：88,937
- 拆字：目标字 88,016，有效覆盖 84,690 字，146,389 个键（3,326 字因拆解含占位符/无读音部件等原因未生成键）
- 笔画：有效覆盖 28,799 字，27,147 个键（跳过 368 行非统一表意文字/部首/格式不符条目）
- 排名覆盖：85,643 字

## 生成规则摘要

1. **拆字**：每个目标字生成两类键
   - 直接部件：把根 IDS 结构展开为可读音部件序列（如 想 → `xiangxin`，靐 → `leileilei`，龘 → `longda`）
   - 完全拆分：把部件继续按其 IDS 展开到底（如 想 → `mumuxin`，淼 → `shuishuishui`，龘 → `longlonglong`）；遇到含占位符/笔画分解的无效子树时保留原部件
   - 每字最多 32 个键、每部件最多 3 个读音、最多 16 个部件、键长上限 64
2. **读音归一化**：`ü/ǖǘǚǜ → v`，去音调、转小写；优先现代辞书读音（`kHanyuPinlu`、`kMandarin`、`kXHC1983`、`kTGHZ2013`），`kHanyuPinyin` 仅兜底；常见部首/偏旁补充人工别名表（如 氵→shui、扌→shou、辶→zou、疒→chuang）
3. **笔画**：`order.tsv` 中数字 1–5 映射为 `h/s/p/n/z`，仅保留统一表意文字且笔画数/序列校验一致的行
4. **排名**：GB2312 一级字（按区位码）> GB2312 二级字 > 基本区其余（按码位）> 扩展 A（按码位）> 扩展 B 及以后（按码位）

## 更新数据时

1. 修改 `scripts/gen_data.py` 中 `SOURCES` 的 URL 与 sha256（以及 `data/README.md`、`NOTICE.md` 中的版本说明）。
2. 运行 `uv run --locked scripts/gen_data.py` 重新生成并更新本文件统计数字。
3. 运行 `ctest --test-dir build --output-on-failure` 确认 `test_lookup` / `test_integration` 通过。
