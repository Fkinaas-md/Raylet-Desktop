#!/bin/sh
set -eu
unset http_proxy https_proxy HTTP_PROXY HTTPS_PROXY all_proxy ALL_PROXY

# 1. Выбор утилиты повышения прав (doas для Chimera/Void/OpenBSD, sudo для остальных)
if [ "$(id -u)" -eq 0 ]; then
    ELEV=""
elif command -v doas >/dev/null 2>&1; then
    ELEV="doas"
elif command -v sudo >/dev/null 2>&1; then
    ELEV="sudo"
else
    echo "Ошибка: не найден doas или sudo. Запустите скрипт от root." >&2
    exit 1
fi

# 2. Автоматическая установка сборочных и рантайм-зависимостей
echo "[1/4] Установка системных зависимостей..."
if command -v apk >/dev/null 2>&1; then
    $ELEV apk add --no-cache meson ninja clang lld pkgconf \
        gtk4-devel libadwaita-devel json-glib-devel libsoup3-devel \
        curl unzip ca-certificates
elif command -v xbps-install >/dev/null 2>&1; then
    $ELEV xbps-install -Sy meson ninja gcc pkg-config \
        gtk4-devel libadwaita-devel json-glib-devel libsoup3-devel \
        curl unzip ca-certificates
elif command -v pacman >/dev/null 2>&1; then
    $ELEV pacman -S --needed --noconfirm meson ninja base-devel pkgconf \
        gtk4 libadwaita json-glib libsoup3 curl unzip ca-certificates
elif command -v dnf >/dev/null 2>&1; then
    $ELEV dnf install -y meson ninja-build gcc pkgconf-pkg-config \
        gtk4-devel libadwaita-devel json-glib-devel libsoup3-devel \
        curl unzip ca-certificates
elif command -v apt-get >/dev/null 2>&1; then
    $ELEV apt-get update
    $ELEV apt-get install -y meson ninja-build build-essential pkg-config \
        libgtk-4-dev libadwaita-1-dev libjson-glib-dev libsoup-3.0-dev \
        curl unzip ca-certificates
elif command -v zypper >/dev/null 2>&1; then
    $ELEV zypper install -y meson ninja gcc pkg-config \
        gtk4-devel libadwaita-devel json-glib-devel libsoup-devel \
        curl unzip ca-certificates
else
    echo "Ошибка: неизвестный пакетный менеджер. Установите зависимости вручную." >&2
    exit 1
fi

# 3. Определение архитектуры под релизы XTLS/Xray-core
ARCH_RAW="$(uname -m)"
case "$ARCH_RAW" in
    x86_64|amd64)   XRAY_ARCH="64" ;;
    aarch64|arm64)  XRAY_ARCH="arm64-v8a" ;;
    armv7l)         XRAY_ARCH="arm32-v7a" ;;
    *)
        echo "Ошибка: неподдерживаемая архитектура $ARCH_RAW" >&2
        exit 1
        ;;
esac

TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT

echo "[2/4] Получение последней версии Xray-core ($XRAY_ARCH)..."
TAG="$(curl -fsSL https://api.github.com/repos/XTLS/Xray-core/releases/latest \
    | sed -n 's/.*"tag_name":[[:space:]]*"\([^"]*\)".*/\1/p' | head -n 1)"

if [ -z "$TAG" ]; then
    echo "Ошибка: не удалось получить тег последнего релиза Xray-core с GitHub API." >&2
    exit 1
fi

ZIP_NAME="Xray-linux-${XRAY_ARCH}.zip"
DOWNLOAD_URL="https://github.com/XTLS/Xray-core/releases/download/${TAG}/${ZIP_NAME}"

echo "[3/4] Скачивание и установка Xray ${TAG}..."
curl -fL "$DOWNLOAD_URL" -o "${TMP_DIR}/${ZIP_NAME}"
unzip -oq "${TMP_DIR}/${ZIP_NAME}" -d "${TMP_DIR}/xray_unpacked"

$ELEV install -d -m 755 /usr/local/bin /usr/local/share/xray /usr/local/share/applications
$ELEV install -m 755 "${TMP_DIR}/xray_unpacked/xray" /usr/local/bin/xray
$ELEV install -m 644 "${TMP_DIR}/xray_unpacked/geoip.dat" /usr/local/share/xray/geoip.dat
$ELEV install -m 644 "${TMP_DIR}/xray_unpacked/geosite.dat" /usr/local/share/xray/geosite.dat

echo "[4/4] Сборка и установка Raylet..."
if [ ! -d "build" ]; then
    meson setup build --buildtype=release
else
    meson setup build --reconfigure --buildtype=release
fi

ninja -C build
$ELEV ninja -C build install

cat << 'DESKTOP' > "${TMP_DIR}/org.raylet.app.desktop"
[Desktop Entry]
Type=Application
Name=Raylet
Comment=Minimalist Xray VPN Client
Exec=raylet
Icon=network-vpn-symbolic
Terminal=false
Categories=Network;Utility;
StartupWMClass=org.raylet.app
DESKTOP
$ELEV install -m 644 "${TMP_DIR}/org.raylet.app.desktop" /usr/local/share/applications/org.raylet.app.desktop

echo "Готово! Зависимости, Xray ${TAG} и Raylet установлены. Запуск: raylet"
