#!/usr/bin/env bash
set -euo pipefail

REPO_URL="${LETHE_REPO_URL:-https://github.com/p4nika19/lethe.git}"
PREFIX="/usr/local"
BIN_DIR="$PREFIX/bin"
DESKTOP_FILE="/usr/share/applications/lethe.desktop"
ICON_FILE="/usr/share/icons/hicolor/scalable/apps/lethe.svg"
POLKIT_FILE="/usr/share/polkit-1/actions/org.lethe.vpn.policy"
SERVICE_FILE="/etc/systemd/system/lethed.service"

REMOTE_MODE=0
TMP_CLONE_DIR=""
BASH_SOURCE_PATH="${BASH_SOURCE[0]:-}"
if [[ -n "$BASH_SOURCE_PATH" && -f "$BASH_SOURCE_PATH" ]]; then
    CANDIDATE_DIR="$(cd -- "$(dirname -- "$BASH_SOURCE_PATH")" && pwd)"
    if [[ -f "$CANDIDATE_DIR/xmake.lua" ]]; then
        SCRIPT_DIR="$CANDIDATE_DIR"
    else
        REMOTE_MODE=1
        SCRIPT_DIR=""
    fi
else
    REMOTE_MODE=1
    SCRIPT_DIR=""
fi
BUILD_DIR="${SCRIPT_DIR:+$SCRIPT_DIR/build/linux/x86_64/release}"

cleanup() {
    if [[ -n "$TMP_CLONE_DIR" && -d "$TMP_CLONE_DIR" ]]; then
        rm -rf "$TMP_CLONE_DIR"
    fi
}
trap cleanup EXIT

# Colors (disabled if stdout is not a tty)
if [[ -t 1 ]]; then
    C_RESET='\033[0m'
    C_BOLD='\033[1m'
    C_GREEN='\033[0;32m'
    C_YELLOW='\033[0;33m'
    C_RED='\033[0;31m'
    C_CYAN='\033[0;36m'
else
    C_RESET='' C_BOLD='' C_GREEN='' C_YELLOW='' C_RED='' C_CYAN=''
fi

info() { printf "${C_CYAN}[Lethe]${C_RESET} %s\n" "$*"; }
ok()   { printf "${C_GREEN}[OK]${C_RESET} %s\n" "$*"; }
warn() { printf "${C_YELLOW}[!]${C_RESET} %s\n" "$*"; }
err()  { printf "${C_RED}[Ошибка]${C_RESET} %s\n" "$*" >&2; }

if [[ $EUID -eq 0 ]]; then
    err "Запускайте скрипт от обычного пользователя (без sudo) — права root будут запрошены автоматически только на этапе установки системных файлов."
    exit 1
fi

prompt_read() {
    local prompt="$1"
    local varname="$2"
    local default_val="${3:-}"
    local value=""
    if [[ -t 0 ]]; then
        read -r -p "$prompt" value || value="$default_val"
    elif [[ -r /dev/tty ]]; then
        read -r -p "$prompt" value </dev/tty || value="$default_val"
    else
        value="$default_val"
    fi
    printf -v "$varname" '%s' "$value"
}

require_sudo() {
    if ! command -v sudo >/dev/null 2>&1; then
        err "Утилита sudo не найдена."
        exit 1
    fi
    sudo -v
}

ensure_source_tree() {
    if [[ -n "$SCRIPT_DIR" && -f "$SCRIPT_DIR/xmake.lua" ]]; then
        BUILD_DIR="$SCRIPT_DIR/build/linux/x86_64/release"
        return 0
    fi
    if ! command -v git >/dev/null 2>&1; then
        err "Утилита git не найдена — установите git для загрузки исходников Lethe."
        exit 1
    fi
    TMP_CLONE_DIR="$(mktemp -d -t lethe-install.XXXXXX)"
    info "Клонирование репозитория $REPO_URL..."
    git clone --depth 1 "$REPO_URL" "$TMP_CLONE_DIR"
    SCRIPT_DIR="$TMP_CLONE_DIR"
    BUILD_DIR="$SCRIPT_DIR/build/linux/x86_64/release"
}

compile_translations_if_needed() {
    local ts="$SCRIPT_DIR/client/translations/lethe_ru.ts"
    local qm="$SCRIPT_DIR/client/ui/resources/i18n/lethe_ru.qm"
    local lrel=""
    if [[ -x /usr/lib/qt6/bin/lrelease ]]; then
        lrel="/usr/lib/qt6/bin/lrelease"
    elif command -v lrelease-qt6 >/dev/null 2>&1; then
        lrel="$(command -v lrelease-qt6)"
    elif command -v lrelease >/dev/null 2>&1; then
        lrel="$(command -v lrelease)"
    fi
    if [[ -n "$lrel" && -f "$ts" && ( ! -f "$qm" || "$ts" -nt "$qm" ) ]]; then
        info "Компиляция русской локализации..."
        "$lrel" "$ts" -qm "$qm"
    fi
}

build_project() {
    local force_rebuild="${1:-0}"
    ensure_source_tree
    local needs_build="$force_rebuild"
    if [[ "$needs_build" == "0" ]]; then
        if [[ ! -x "$BUILD_DIR/lethe" || ! -x "$BUILD_DIR/lethed" || ! -x "$BUILD_DIR/lethe-ctl" ]]; then
            needs_build="1"
        elif find "$SCRIPT_DIR/common" "$SCRIPT_DIR/daemon" "$SCRIPT_DIR/client" "$SCRIPT_DIR/cli" "$SCRIPT_DIR/xmake.lua" \
             -type f -newer "$BUILD_DIR/lethe" -print -quit 2>/dev/null | grep -q .; then
            info "Обнаружены изменённые исходники — выполняется пересборка..."
            needs_build="1"
        fi
    fi
    if [[ "$needs_build" == "0" ]]; then
        info "Найдена актуальная release-сборка в $BUILD_DIR"
        return 0
    fi
    if ! command -v xmake >/dev/null 2>&1; then
        err "xmake не найден в PATH — установите xmake и зависимости сборки (clang, qt6-base, qt6-declarative, qt6-svg, libsodium, zlib, qrencode, zxing-cpp)."
        exit 1
    fi
    local mold_flag="--use_mold=false"
    if command -v mold >/dev/null 2>&1; then
        mold_flag="--use_mold=true"
    fi
    compile_translations_if_needed
    info "Сборка Lethe (Clang, release)..."
    (
        cd "$SCRIPT_DIR"
        if ! xmake f -m release --toolchain=clang --ld=clang++ "$mold_flag" -y; then
            err "Не удалось сконфигурировать сборку xmake."
            exit 1
        fi
        xmake build
    )
    if [[ ! -x "$BUILD_DIR/lethe" || ! -x "$BUILD_DIR/lethed" || ! -x "$BUILD_DIR/lethe-ctl" ]]; then
        err "Сборка завершилась без ожидаемых бинарников в $BUILD_DIR."
        exit 1
    fi
    ok "Сборка завершена успешно."
}

cleanup_local_shadow_copies() {
    local found=()
    for b in lethe lethed lethe-ctl; do
        if [[ -e "$HOME/.local/bin/$b" ]]; then
            found+=("$HOME/.local/bin/$b")
        fi
    done
    if [[ ${#found[@]} -gt 0 ]]; then
        warn "Обнаружены старые копии в ~/.local/bin (они могут перекрывать /usr/local/bin в PATH):"
        printf "  - %s\n" "${found[@]}"
        local ans=""
        prompt_read "Удалить старые копии из ~/.local/bin? [Y/n]: " ans "y"
        if [[ -z "$ans" || "$ans" =~ ^[YyДд]$ ]]; then
            rm -f "${found[@]}"
            ok "Старые копии в ~/.local/bin удалены."
        fi
    fi
}

refresh_desktop_caches() {
    if command -v update-desktop-database >/dev/null 2>&1; then
        sudo update-desktop-database /usr/share/applications 2>/dev/null || true
    fi
    if command -v gtk-update-icon-cache >/dev/null 2>&1; then
        sudo gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor 2>/dev/null || true
    fi
}

stop_running_lethed() {
    if command -v systemctl >/dev/null 2>&1 && systemctl list-unit-files lethed.service >/dev/null 2>&1; then
        sudo systemctl stop lethed.service 2>/dev/null || true
    fi
    # Stop any manually/pkexec-launched lethed instance gracefully so routes/DNS/nftables roll back cleanly
    if pgrep -x lethed >/dev/null 2>&1; then
        info "Остановка запущенного процесса lethed..."
        sudo pkill -TERM -x lethed 2>/dev/null || true
        for _ in $(seq 1 25); do
            if ! pgrep -x lethed >/dev/null 2>&1; then
                break
            fi
            sleep 0.2
        done
        if pgrep -x lethed >/dev/null 2>&1; then
            warn "lethed не завершился за 5 секунд — принудительное завершение..."
            sudo pkill -KILL -x lethed 2>/dev/null || true
        fi
    fi
}

install_files() {
    require_sudo
    stop_running_lethed

    info "Установка бинарников в $BIN_DIR..."
    sudo install -Dm755 "$BUILD_DIR/lethe"     "$BIN_DIR/lethe"
    sudo install -Dm755 "$BUILD_DIR/lethed"    "$BIN_DIR/lethed"
    sudo install -Dm755 "$BUILD_DIR/lethe-ctl" "$BIN_DIR/lethe-ctl"

    info "Интеграция в систему (.desktop, иконка, Polkit, systemd)..."
    sudo install -Dm644 "$SCRIPT_DIR/deploy/linux/lethe.desktop"       "$DESKTOP_FILE"
    sudo install -Dm644 "$SCRIPT_DIR/deploy/linux/lethe.svg"           "$ICON_FILE"
    sudo install -Dm644 "$SCRIPT_DIR/deploy/linux/org.lethe.vpn.policy" "$POLKIT_FILE"
    sudo install -Dm644 "$SCRIPT_DIR/deploy/linux/lethed.service"      "$SERVICE_FILE"

    if command -v systemctl >/dev/null 2>&1; then
        sudo systemctl daemon-reload
        sudo systemctl enable --now lethed.service
        ok "Служба lethed.service включена и запущена."
    else
        warn "systemd не обнаружен — службу lethed нужно запускать вручную или через Polkit из GUI."
    fi

    refresh_desktop_caches
    cleanup_local_shadow_copies
}

action_install() {
    info "=== Установка Lethe в систему ==="
    build_project 0
    install_files
    ok "Lethe установлен! Запускайте из меню приложений или командой: lethe"
}

action_update() {
    info "=== Обновление Lethe ==="
    if pgrep -x lethe >/dev/null 2>&1; then
        warn "Обнаружен запущенный GUI-клиент lethe — закрываю перед обновлением..."
        pkill -TERM -x lethe 2>/dev/null || true
        sleep 0.5
    fi
    build_project 1
    install_files
    ok "Lethe успешно пересобран и обновлён до актуальной версии."
}

action_uninstall() {
    info "=== Удаление Lethe из системы ==="
    require_sudo

    if pgrep -x lethe >/dev/null 2>&1; then
        pkill -TERM -x lethe 2>/dev/null || true
        sleep 0.3
    fi

    if command -v systemctl >/dev/null 2>&1; then
        sudo systemctl disable --now lethed.service 2>/dev/null || true
    fi
    stop_running_lethed

    sudo rm -f \
        "$BIN_DIR/lethe" \
        "$BIN_DIR/lethed" \
        "$BIN_DIR/lethe-ctl" \
        "$DESKTOP_FILE" \
        "$ICON_FILE" \
        "$POLKIT_FILE" \
        "$SERVICE_FILE" \
        /var/log/lethed.log
    sudo rm -rf /run/lethed

    if command -v systemctl >/dev/null 2>&1; then
        sudo systemctl daemon-reload
    fi
    refresh_desktop_caches
    ok "Системные файлы и служба Lethe удалены."

    cleanup_local_shadow_copies

    if [[ -d "$HOME/.config/Lethe" || -d "$HOME/.local/share/Lethe" || -f "$HOME/.config/autostart/lethe.desktop" ]]; then
        local ans=""
        prompt_read "Удалить также пользовательские настройки и зашифрованные профили (~/.config/Lethe, ~/.local/share/Lethe)? [y/N]: " ans "n"
        if [[ "$ans" =~ ^[YyДд]$ ]]; then
            rm -rf "$HOME/.config/Lethe" "$HOME/.local/share/Lethe" "$HOME/.config/autostart/lethe.desktop"
            ok "Пользовательские данные Lethe удалены."
        else
            info "Пользовательские настройки и профили сохранены."
        fi
    fi
}

action_status() {
    printf "\n${C_BOLD}Статус установки Lethe:${C_RESET}\n"
    for f in "$BIN_DIR/lethe" "$BIN_DIR/lethed" "$BIN_DIR/lethe-ctl" "$SERVICE_FILE" "$DESKTOP_FILE" "$ICON_FILE" "$POLKIT_FILE"; do
        if [[ -e "$f" ]]; then
            printf "  ${C_GREEN}✓${C_RESET} %s\n" "$f"
        else
            printf "  ${C_YELLOW}✗${C_RESET} %s (не установлен)\n" "$f"
        fi
    done
    if command -v systemctl >/dev/null 2>&1; then
        local st
        st="$(systemctl is-active lethed.service 2>/dev/null || true)"
        printf "  systemd lethed.service: ${C_BOLD}%s${C_RESET}\n" "${st:-inactive}"
    fi
    if [[ -S /run/lethed/daemon.sock ]]; then
        printf "  IPC сокет: ${C_GREEN}/run/lethed/daemon.sock (активен)${C_RESET}\n"
    else
        printf "  IPC сокет: ${C_YELLOW}отсутствует${C_RESET}\n"
    fi
    echo ""
}

show_menu() {
    printf "\n${C_BOLD}Lethe (AmneziaWG VPN) — Мастер установки${C_RESET}\n"
    echo "  1) Установить в систему (бинарники, служба lethed, ярлык, иконка, Polkit)"
    echo "  2) Обновить установленную версию (пересборка + перезапуск службы)"
    echo "  3) Удалить из системы"
    echo "  4) Проверить статус установки"
    echo "  0) Выход"
    echo ""
    local choice=""
    prompt_read "Выберите действие [1/2/3/4/0]: " choice "0"
    case "$choice" in
        1) action_install ;;
        2) action_update ;;
        3) action_uninstall ;;
        4) action_status ;;
        0) exit 0 ;;
        *) err "Неверный выбор: $choice"; exit 1 ;;
    esac
}

case "${1:-}" in
    --install|-i)   action_install ;;
    --update|-u)    action_update ;;
    --uninstall|-r) action_uninstall ;;
    --status|-s)    action_status ;;
    --menu|-m)      show_menu ;;
    --help|-h)
        echo "Использование: $0 [--install | --update | --uninstall | --status | --menu]"
        echo "При локальном запуске без аргументов открывает интерактивное меню."
        echo "При запуске через 'curl -fsSL ... | bash' автоматически клонирует, собирает и устанавливает Lethe."
        ;;
    "")
        if [[ "$REMOTE_MODE" == "1" ]]; then
            action_install
        else
            show_menu
        fi
        ;;
    *)  err "Неизвестный аргумент: $1"; exit 1 ;;
esac
