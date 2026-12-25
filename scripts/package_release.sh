#!/usr/bin/env bash
# fcitx5-umode 发布包打包脚本（维护者用）
#
# 职责：
#   - 以 Release 模式构建插件，把运行所需文件打进一个自包含 tar.gz，
#     供普通用户下载后直接运行包内 install.sh 安装，无需 cmake、编译器或 -dev 包。
#   - 产物写入 dist/：fcitx5-umode-<版本>-linux-<架构>.tar.gz 及同名 .sha256。
#
# 用法：
#   scripts/package_release.sh
#   （版本号取自 CMakeLists.txt 的 project(... VERSION ...)，架构取自 uname -m）

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

# 从 CMakeLists.txt 读取 project() 中声明的版本号，保证与插件构建版本一致。
VERSION="$(sed -n 's/^project(fcitx5-umode VERSION \([^ )]*\).*/\1/p' "${ROOT_DIR}/CMakeLists.txt")"
if [[ -z "${VERSION}" ]]; then
    echo "错误: 无法从 CMakeLists.txt 解析版本号" >&2
    exit 1
fi
ARCH="$(uname -m)"
PKG_NAME="fcitx5-umode-${VERSION}-linux-${ARCH}"

echo "[1/4] 构建插件（Release）..."
cmake -S "${ROOT_DIR}" -B "${ROOT_DIR}/build" -DCMAKE_BUILD_TYPE=Release
cmake --build "${ROOT_DIR}/build" -j "$(nproc)"

if [[ ! -f "${ROOT_DIR}/build/libumode.so" ]]; then
    echo "错误: 构建后未找到 build/libumode.so" >&2
    exit 1
fi

echo "[2/4] 组装发布目录 ${PKG_NAME} ..."
DIST_DIR="${ROOT_DIR}/dist"
STAGE_PARENT="${DIST_DIR}/${PKG_NAME}"
rm -rf "${STAGE_PARENT}" "${DIST_DIR}/${PKG_NAME}.tar.gz" "${DIST_DIR}/${PKG_NAME}.tar.gz.sha256"
mkdir -p "${STAGE_PARENT}/data"

# 发布包根目录布局与 install.sh 的预编译模式约定一致：
#   根目录需同时存在 libumode.so、umode.conf.in、data/。
install -m 0755 "${ROOT_DIR}/build/libumode.so" "${STAGE_PARENT}/libumode.so"
install -m 0644 "${ROOT_DIR}/assets/addon/umode.conf.in" "${STAGE_PARENT}/umode.conf.in"
install -m 0755 "${ROOT_DIR}/scripts/install.sh" "${STAGE_PARENT}/install.sh"
install -m 0755 "${ROOT_DIR}/scripts/uninstall.sh" "${STAGE_PARENT}/uninstall.sh"
install -m 0644 "${ROOT_DIR}/README.md" "${ROOT_DIR}/LICENSE" "${ROOT_DIR}/NOTICE.md" "${STAGE_PARENT}/"
for data_file in chaizi.tsv strokes.tsv ranks.tsv; do
    install -m 0644 "${ROOT_DIR}/data/${data_file}" "${STAGE_PARENT}/data/${data_file}"
done

# 面向普通用户的简短安装说明（README 偏开发，保留作为完整参考）。
cat >"${STAGE_PARENT}/INSTALL.md" <<EOF
# fcitx5-umode ${VERSION} 预编译发布包（linux-${ARCH}）

## 安装

\`\`\`bash
./install.sh
\`\`\`

无需 sudo，也无需 cmake、编译器或任何 -dev 包；脚本会把插件装到 \`~/.local\`。
安装后重启 fcitx5 生效：

\`\`\`bash
fcitx5-remote -e; sleep 0.5; fcitx5 -d
\`\`\`

## 运行要求

- 系统已安装 fcitx5 和 fcitx5 拼音（pinyin）。
- 本包在 Linux Mint 22.3 / Ubuntu 24.04（fcitx5 5.1.x，${ARCH}）上构建；
  其它发行版或 fcitx5 版本若加载失败，请改用源码安装（见 README.md）。

## 卸载

\`\`\`bash
./uninstall.sh            # 保留配置
./uninstall.sh --purge    # 同时删除配置
\`\`\`
EOF

echo "[3/4] 生成压缩包与校验文件 ..."
tar -C "${DIST_DIR}" -czf "${DIST_DIR}/${PKG_NAME}.tar.gz" "${PKG_NAME}"
# 校验文件内只记录压缩包文件名（相对 dist/），便于用户下载后在该目录直接 sha256sum -c。
(
    cd "${DIST_DIR}"
    sha256sum "${PKG_NAME}.tar.gz" >"${PKG_NAME}.tar.gz.sha256"
)

echo "[4/4] 打包完成："
echo "  ${DIST_DIR}/${PKG_NAME}.tar.gz"
echo "  ${DIST_DIR}/${PKG_NAME}.tar.gz.sha256"
