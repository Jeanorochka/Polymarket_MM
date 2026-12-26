#!/usr/bin/env bash
# Native Arch x86-64 bundle. Qt is provided by pacman. The SDK remains opt-in.
set -euo pipefail
cd "$(dirname "$0")/.."
version="$(tr -d '\r\n' < VERSION.txt)"
[[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ && "$(uname -m)" = x86_64 ]]
build="$(mktemp -d)"
trap 'rm -rf -- "$build"' EXIT
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software QML_DISABLE_DISK_CACHE=1
cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build "$build" --parallel 3
ctest --test-dir "$build" --output-on-failure --timeout 150 --no-tests=error

# Package only the fresh executable, launchers, icon and public documentation.
stage="$build/Polymarket_MM"
mkdir -p "$stage" release
scripts=(setup-trading.sh register-icon.sh)
docs=(README.md README.ru.md README.zh-CN.md docs/BUILD.md docs/{books,pair,scanner}-{en,ru,zh-CN}.png ui/icon.png)
for source in "${scripts[@]}" "${docs[@]}"; do
    [[ -f "$source" && ! -L "$source" ]]
done
install -m 755 "$build/pmarbitrage" "${scripts[@]}" "$stage/"
for source in "${docs[@]}"; do
    install -Dm 644 "$source" "$stage/$source"
done
strip --strip-unneeded "$stage/pmarbitrage"
timeout 90 "$stage/pmarbitrage" --self-test
tar -czf "release/Polymarket_MM-$version-Arch-x86_64.tar.gz" --owner=0 --group=0 -C "$stage" \
    pmarbitrage "${scripts[@]}" "${docs[@]}"
