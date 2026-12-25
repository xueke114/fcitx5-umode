# NOTICE

fcitx5-umode 项目代码与生成的数据文件（`data/chaizi.tsv`、`data/strokes.tsv`、`data/ranks.tsv`、`data/meta.json`）整体以 **GPL-2.0-or-later** 授权发布（见 `LICENSE`）。

生成数据使用了以下第三方数据源：

## 1. cjkvi-ids（拆字结构）

- 文件：`ids.txt`
- 仓库：<https://github.com/cjkvi/cjkvi-ids>
- 固定版本：commit `86b4d16159f0079437870408f0ca186e529015db`
- 校验和：`bfc70a8c09f9f5616ebf0543bd6681e67314e9f7ae2307e5ae8c6f15bdc5c6a6`
- 授权：该文件源自 [CHISE project](http://www.chise.org/)，按其条款（GPLv2）分发；详见仓库 README 的 Licenses 一节。
- 用途：生成 `data/chaizi.tsv` 的汉字拆解结构。

## 2. Unicode Unihan Database（部件读音）

- 文件：`Unihan.zip` 中的 `Unihan_Readings.txt`
- 来源：<https://www.unicode.org/Public/18.0.0/ucd/Unihan.zip>
- 版本：Unicode 18.0.0
- 校验和：`4c93ea9c1f636451729a840978f1667a53886af37ba854fdcce109721c63d43e`
- 授权：Unicode License（<https://www.unicode.org/license.txt>）
- 用途：提取部件现代读音（`kHanyuPinlu`、`kMandarin`、`kXHC1983`、`kTGHZ2013`、`kHanyuPinyin`）。

## 3. han-ideographs-stroke-order（笔顺数据）

- 文件：`order.tsv`
- 仓库：<https://github.com/takushun-wu/han-ideographs-stroke-order>
- 固定版本：commit `9fda75e04642ea9aec17afa0434c91b2fd6a90df`
- 校验和：`6fd0eb71a25d9e5387702a523df2e14312fd8f853d8a321ed7dc0f1db2c9e169`
- 授权：CC0-1.0（<https://creativecommons.org/publicdomain/zero/1.0/>）
- 用途：生成 `data/strokes.tsv` 的笔顺序列（数字 1–5 映射为 h/s/p/n/z）。

## 4. 其他

- 候选排序使用 Python 标准库 `gb2312` 编解码器判断 GB2312 一级/二级字，仅用于排序分桶。
- 常见部首/偏旁读音别名表（`scripts/gen_data.py` 中的 `RADICAL_ALIASES`）为本项目人工整理。
