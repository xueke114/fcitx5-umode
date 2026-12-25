#!/usr/bin/env bash
# fcitx5-umode 卸载脚本（用户级，无需 sudo）
#
# 默认删除安装的库、addon 描述和数据文件；用户配置 ~/.config/fcitx5/conf/umode.conf
# 默认保留，只有传入 --purge 才一并删除。
#
# 用法：
#   scripts/uninstall.sh [--prefix /path/to/prefix] [--purge]

set -euo pipefail

PREFIX="${HOME}/.local"
PURGE=0

usage() {
    cat <<'EOF'
用法: scripts/uninstall.sh [选项]
  --prefix <dir>   安装前缀（默认 $HOME/.local）
  --purge          同时删除用户配置 ~/.config/fcitx5/conf/umode.conf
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
        --purge)
            PURGE=1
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

rm -f "${PREFIX}/lib/fcitx5/libumode.so"
rm -f "${PREFIX}/share/fcitx5/addon/umode.conf"
rm -rf "${PREFIX}/share/fcitx5/umode"

if [[ "${PURGE}" -eq 1 ]]; then
    CONFIG_HOME="${XDG_CONFIG_HOME:-${HOME}/.config}"
    rm -f "${CONFIG_HOME}/fcitx5/conf/umode.conf"
    echo "已删除用户配置 ${CONFIG_HOME}/fcitx5/conf/umode.conf"
fi

echo "已卸载 fcitx5-umode 安装文件（前缀 ${PREFIX}）。"
echo "重启 fcitx5 后生效（fcitx5-remote -e; sleep 0.5; fcitx5 -d 或注销重新登录）。"
