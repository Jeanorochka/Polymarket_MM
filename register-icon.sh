#!/usr/bin/env bash
# Register the packaged icon with the desktop without starting the app.
set -euo pipefail
cd -- "$(dirname -- "$0")"
app="$(pwd -P)"
[[ -x pmarbitrage && -s ui/icon.png ]] || { echo 'Не найдены pmarbitrage или ui/icon.png.' >&2; exit 1; }
# Use only literal paths in the desktop file. Guard reserved Exec field characters.
if [[ "$app" == *['"\$%`']* || "$app" == *$'\n'* || "$app" == *$'\r'* ]]; then
    echo 'Путь к папке содержит специальный символ. Ярлык не создан.' >&2
    exit 1
fi
menu="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
link="$menu/pmarbitrage.desktop"
mkdir -p -- "$menu"
if [[ ( -L "$link" || -e "$link" ) && ! "$link" -ef "$app/pmarbitrage.desktop" ]]; then
    echo "Существующий ярлык $link оставлен без изменений." >&2
    exit 0
fi
tmp="$(mktemp .pmarbitrage.desktop.XXXXXXXX)"
trap 'rm -f -- "$tmp"' EXIT
cat > "$tmp" <<EOF
[Desktop Entry]
Type=Application
Name=PM Arbitrage
GenericName=Polymarket pair monitor
GenericName[ru]=Парные стаканы Polymarket
Exec="$app/pmarbitrage"
Icon=$app/ui/icon.png
Terminal=false
Categories=Office;Finance;
StartupWMClass=pmarbitrage
EOF
chmod 755 "$tmp"
mv -fT -- "$tmp" pmarbitrage.desktop
if [[ ! -L "$link" && ! -e "$link" ]]; then
    ln -s -- "$app/pmarbitrage.desktop" "$link"
fi
