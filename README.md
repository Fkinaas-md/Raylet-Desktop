<div align="center">

# Raylet

Минималистичный десктопный Xray-клиент на **C11**, **GTK4** и **libadwaita** в стиле KISS.

[![C11](https://img.shields.io/badge/C-C11-18181b?style=flat-square)](#)
[![GTK4](https://img.shields.io/badge/UI-GTK4%20%2B%20libadwaita-18181b?style=flat-square)](#)
[![Xray](https://img.shields.io/badge/Core-Xray--core-18181b?style=flat-square)](#)

</div>

---

## Скриншоты

<div align="center">

<img src="screenshots/main.png" alt="Главное окно Raylet" width="600" /><br>
<sub>Главное окно и список серверов</sub>

<img src="screenshots/settings.png" alt="Настройки Raylet" width="400" /><br>
<sub>Настройки маршрутизации, DNS и Anti-DPI</sub>

<img src="screenshots/logs.png" alt="Логи Raylet и Xray" width="1000" /><br>
<sub>Журнал клиента и ядра Xray</sub>

</div>

---

## Возможности

* **Нативный интерфейс:** написан на C11 с использованием `GTK4` и `libadwaita`, виртуализированный список серверов на `GtkListView` и сохранение геометрии окна.
* **Протоколы и импорт:** парсинг `vless://` и `trojan://` ссылок, импорт из буфера обмена (включая Base64-подписки), отображение лимита трафика и срока действия по заголовкам подписки.
* **Режимы работы:** системный прокси (`org.gnome.system.proxy` + `~/.config/raylet/proxy.env`), локальные порты (SOCKS5 / HTTP) и `TUN`-интерфейс через `pkexec`.
* **Маршрутизация и Anti-DPI:** обход РФ (`geoip:ru`, `geosite:category-ru`, `.ru`/`.рф`), блокировка рекламы (`geosite:category-ads-all`), фильтрация по списку доменов, `FakeDNS` и фрагментация трафика (`fragment`).
* **Диагностика:** асинхронный TCP-пинг серверов с цветовой индикацией и отдельное окно логов клиента и `xray`.
* **Независимость от окружения:** работает на `glibc` и `musl`, в X11 и Wayland без привязки к конкретному DE.

---

## Быстрая установка

```sh
git clone [https://github.com/Fkinaas-md/Raylet.git](https://github.com/Fkinaas-md/Raylet.git)
cd Raylet
chmod +x install.sh
./install.sh
```

Скрипт `install.sh` автоматически установит зависимости через системный пакетный менеджер, скачает свежий релиз `Xray-core` с базами `geoip.dat` и `geosite.dat` в `/usr/local/bin/xray` и `/usr/local/share/xray/`, соберёт `raylet` и создаст ярлык `org.raylet.app.desktop`.

---

## Ручная сборка

Зависимости: `gtk4`, `libadwaita-1`, `json-glib-1.0`, `libsoup-3.0`, `meson`, `ninja` и `pkg-config`.

```sh
meson setup build --buildtype=release
ninja -C build
sudo ninja -C build install
```

---

## Лицензия

GPL-3.0. См. файл `LICENSE`.
