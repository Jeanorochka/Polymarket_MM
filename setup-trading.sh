#!/usr/bin/env bash
# Explicit one-time setup. Never receives wallet secrets.
set -euo pipefail
umask 077
root="${XDG_DATA_HOME:-$HOME/.local/share}/polybook"
venv="$root/sdk-0.24.0"
mkdir -p "$root"
test -x /usr/bin/secret-tool || echo 'Для сохранения ключа нужен пакет libsecret.' >&2
test -x /usr/bin/uv || { echo 'Нужен пакет uv.' >&2; exit 1; }
unset UV_INDEX UV_INDEX_URL UV_EXTRA_INDEX_URL UV_DEFAULT_INDEX UV_FIND_LINKS UV_NO_INDEX UV_CONFIG_FILE UV_INSECURE_HOST
if [[ ! -x "$venv/bin/python" ]]; then
    /usr/bin/uv --no-config venv --no-project --python 3.13 "$venv"
fi
/usr/bin/uv --no-config pip install --python "$venv/bin/python" --default-index https://pypi.org/simple --verify-hashes -r - <<'REQ'
polymarket-client==0.24.0 --hash=sha256:b0cccf68c91b278f14c1b915e478a8691af8883bd094c3fbef918bcacd64df0d
REQ
"$venv/bin/python" -I -c 'from polymarket import SecureClient; from importlib.metadata import version; assert version("polymarket-client") == "0.24.0"; assert all(hasattr(SecureClient, x) for x in ("create_limit_order", "post_order", "list_open_orders", "cancel_order", "get_order_book", "get_closed_only_mode", "list_wallet_open_orders"))'
touch "$venv/.polybook-ready"
echo 'Торговый модуль установлен.'
