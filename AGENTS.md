# AGENTS.md — fcitx5-umode

fcitx5 拼音 U 模式插件（拆字 + 笔画）。`docs/plan/2026-12-25-umode-plan.md` 为初版冻结规格，后续变更以 README/源码为准；数据规则见 `data/README.md`；源码文件头有职责与不直观约束说明。

## 常用命令

- 构建：`cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j`
- 测试：`ctest --test-dir build --output-on-failure`（`test_lookup` 单测 + `test_integration` 隔离进程内集成测试，不碰桌面 fcitx5）
- 重新生成数据：`uv run --locked scripts/gen_data.py`（数据文件已提交，正常无需运行；改脚本后需同步 `data/README.md`/`NOTICE.md`）
- 用户级安装：`scripts/install.sh`（装到 `~/.local`，不自动重启 fcitx5）；卸载：`scripts/uninstall.sh [--purge]`
- 发布包：`scripts/package_release.sh` 生成 `dist/fcitx5-umode-<版本>-linux-<架构>.tar.gz`（预编译模式约定见 `scripts/install.sh` 文件头）
- 构建依赖：`libfcitx5core-dev`、`fcitx5-modules-dev`（集成测试用；预编译发布包不需安装）

## 关键约束 / 坑

- **不要 fork 或替换系统拼音插件**：本插件是独立 addon，在 `PreInputMethod` 阶段拦截按键；触发条件与判据原因见 `src/umode.cpp` 文件头。
- **addon 的 `Library` 必须写绝对路径且不带 `.so` 后缀；模板占位符在注释里也出现，替换必须全局替换**（见 `assets/addon/umode.conf.in`、`scripts/install.sh`）。
- **U 模式激活时先 `keyEvent.filter()` 再处理，Ctrl/Alt/Super 组合键必须在 filter 之前退出放行**（顺序不可调换，见 `src/umode.cpp` 文件头）。
- **候选页大小/翻页键/高亮键在每次进入 U 模式时从拼音插件配置读取**（`loadPinyinSettings()`，读不到退回全局默认并兼容 `+`/小键盘）；不要改回只读全局 `DefaultPageSize`。
- **数据文件由脚本生成，勿手改**；`data/*.tsv` 与 `scripts/gen_data.py` 的源版本/sha256 必须一致；`src/lookup.cpp` 不依赖 fcitx，便于单测。
- **测试必须隔离**：集成测试用 `setupTestingEnvironment` + `build/testenv`，不读写用户 `~/.config/fcitx5`、不启动/重启用户桌面 fcitx5；真实环境生效由用户自行重启或授权后执行。
- 系统升级 fcitx5 后如 ABI 变化需重新 `scripts/install.sh`。
- 提交前按全局规则运行 `precommit-check`；不要写死本机路径/代理地址。
