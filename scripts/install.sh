#!/usr/bin/env bash
# fcitx5-umode 用户级安装脚本（无需 sudo，不修改/不重启系统 fcitx5）
#
# 支持两种运行形态（按脚本所在目录自动识别）：
#   1. 源码目录：scripts/install.sh，调用 cmake 构建 build/libumode.so 后安装；
#      需要 libfcitx5core-dev、fcitx5-modules-dev 与构建工具。
#   2. 预编译发布包：包根目录的 install.sh，旁边直接带 libumode.so、umode.conf.in、
#      data/*.tsv，跳过构建、不依赖 cmake 或任何 -dev 包（普通用户用 Release 包时走这里）。
#
# 安装布局（默认 --prefix "$HOME/.local"）：
#   $PREFIX/lib/fcitx5/libumode.so                 插件动态库
#   $PREFIX/share/fcitx5/addon/umode.conf          addon 描述（Library 写入绝对路径）
#   $PREFIX/share/fcitx5/umode/{chaizi,strokes,ranks}.tsv  运行期数据
#
# 说明：
#   - fcitx5 的 StandardPath::Type::Addon 默认只搜索系统 addon 目录，因此 addon 描述里
#     Library 必须写 libumode 的绝对路径（不含 .so 后缀），用户目录下的 addon 描述文件
#     才会被优先读取并成功加载。
#   - 安装后不会自动杀掉/重启 fcitx5；脚本最后打印重载/重启提示，由用户决定何时生效。
#   - 仅源码模式需要构建依赖：libfcitx5core-dev、fcitx5-modules-dev（测试用）；
#     预编译发布包模式不调用 cmake。
#
# 用法：
#   scripts/install.sh [--prefix /path/to/prefix] [--skip-build]

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROG_NAME="$(basename "${BASH_SOURCE[0]}")"

# 根据脚本所在目录识别源码树或预编译发布包布局，确定各输入文件位置。
# 发布包根目录有 libumode.so + umode.conf.in + data/；源码树则是 scripts/ 下本脚本 + 上一级 CMakeLists.txt。
if [[ -f "${SCRIPT_DIR}/libumode.so" && -f "${SCRIPT_DIR}/umode.conf.in" && -d "${SCRIPT_DIR}/data" ]]; then
    MODE="prebuilt"
    PROJECT_ROOT="${SCRIPT_DIR}"
    CONF_TEMPLATE="${SCRIPT_DIR}/umode.conf.in"
    DATA_SRC_DIR="${SCRIPT_DIR}/data"
    BUILT_SO="${SCRIPT_DIR}/libumode.so"
elif [[ -f "${SCRIPT_DIR}/../CMakeLists.txt" ]]; then
    MODE="source"
    PROJECT_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
    CONF_TEMPLATE="${PROJECT_ROOT}/assets/addon/umode.conf.in"
    DATA_SRC_DIR="${PROJECT_ROOT}/data"
    BUILT_SO="${PROJECT_ROOT}/build/libumode.so"
else
    echo "错误: 无法识别安装脚本所在布局（既不是预编译发布包也不是源码目录）" >&2
    exit 1
fi

PREFIX="${HOME}/.local"
SKIP_BUILD=0

usage() {
    cat <<EOF
用法: ${PROG_NAME} [选项]
  --prefix <dir>   安装前缀（默认 \$HOME/.local）
                   库装到 <prefix>/lib/fcitx5，数据装到 <prefix>/share/fcitx5
  --skip-build     跳过 cmake 构建，直接安装已有的 build/libumode.so
                   （仅源码目录布局有效；发布包默认不构建，无需此选项）
  -h, --help       显示本帮助
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --prefix)
            if [[ $# -lt 2 ]]; then
                echo "错误: --prefix 需要参数" >&2
                exit 2
            fi
            PREFIX="$2"
            shift 2
            ;;
        --skip-build)
            SKIP_BUILD=1
            shift
            ;;
        -h | --help)
            usage
            exit 0
            ;;
        *)
            echo "错误: 未知参数 $1" >&2
            usage >&2
            exit 2
            ;;
    esac
done

# 统一成绝对路径，避免相对路径写入 addon.conf 的 Library 后加载失败。
mkdir -p "${PREFIX}"
PREFIX="$(cd "${PREFIX}" && pwd)"
LIB_DIR="${PREFIX}/lib/fcitx5"
DATA_FCTX_DIR="${PREFIX}/share/fcitx5"
ADDON_CONF_DIR="${DATA_FCTX_DIR}/addon"
UMODE_DATA_DIR="${DATA_FCTX_DIR}/umode"

if [[ "${MODE}" == "prebuilt" ]]; then
    echo "[1/3] 使用发布包内置的预编译插件（无需构建）"
elif [[ "${SKIP_BUILD}" -eq 0 ]]; then
    echo "[1/3] 构建 fcitx5-umode ..."
    cmake -S "${PROJECT_ROOT}" -B "${PROJECT_ROOT}/build" -DCMAKE_BUILD_TYPE=Release
    cmake --build "${PROJECT_ROOT}/build" -j "$(nproc)"
else
    echo "[1/3] 跳过构建（--skip-build）"
fi

if [[ ! -f "${BUILT_SO}" ]]; then
    echo "错误: 未找到 ${BUILT_SO}，请先不带 --skip-build 运行" >&2
    exit 1
fi

echo "[2/3] 安装插件与数据到 ${PREFIX} ..."
for data_file in chaizi.tsv strokes.tsv ranks.tsv; do
    if [[ ! -f "${DATA_SRC_DIR}/${data_file}" ]]; then
        echo "错误: 缺少数据文件 ${DATA_SRC_DIR}/${data_file}；" \
            "源码目录请先运行 uv run --locked scripts/gen_data.py 生成" >&2
        exit 1
    fi
done

mkdir -p "${LIB_DIR}" "${ADDON_CONF_DIR}" "${UMODE_DATA_DIR}"
install -m 0755 "${BUILT_SO}" "${LIB_DIR}/libumode.so"

# 生成 addon.conf：把模板里的占位符全部替换成实际库路径（不含 .so 后缀）。
# 模板注释中也包含占位符，使用全局替换。
TMP_CONF="$(mktemp)"
trap 'rm -f "${TMP_CONF}"' EXIT
# 转义 sed 替换串中的特殊字符（\ & |），避免 --prefix 含这些字符时写坏配置。
ESCAPED_LIB="${LIB_DIR//\\/\\\\}"
ESCAPED_LIB="${ESCAPED_LIB//&/\\&}"
ESCAPED_LIB="${ESCAPED_LIB//|/\\|}"
sed "s|@UMODE_LIBRARY@|${ESCAPED_LIB}/libumode|g" \
    "${CONF_TEMPLATE}" >"${TMP_CONF}"
install -m 0644 "${TMP_CONF}" "${ADDON_CONF_DIR}/umode.conf"

for data_file in chaizi.tsv strokes.tsv ranks.tsv; do
    install -m 0644 "${DATA_SRC_DIR}/${data_file}" "${UMODE_DATA_DIR}/${data_file}"
done

echo "[3/3] 安装完成。"
cat <<EOF
已安装文件：
  ${LIB_DIR}/libumode.so
  ${ADDON_CONF_DIR}/umode.conf
  ${UMODE_DATA_DIR}/{chaizi,strokes,ranks}.tsv

让插件生效（任选其一，均不会丢失拼音用户词库）：
  1. 重启 fcitx5：fcitx5-remote -e; sleep 0.5; fcitx5 -d
     （Cinnamon 下若由系统自启动管理，可注销重新登录）
  2. 或直接注销/重新登录桌面
安装脚本不会自动重启 fcitx5；新 addon 需要 fcitx5 重新启动后才会被加载。
EOF
if [[ "${MODE}" == "prebuilt" ]]; then
    echo "卸载：./uninstall.sh [--prefix <dir>] [--purge]"
else
    echo "卸载：scripts/uninstall.sh [--prefix <dir>] [--purge]"
fi
