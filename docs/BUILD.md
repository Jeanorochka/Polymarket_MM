# Building Polymarket_MM

[English](../README.md) · [Русский](../README.ru.md) · [简体中文](../README.zh-CN.md)

The repository is named Polymarket_MM. The application opens as PM Arbitrage. The desktop UI uses C++17 and Qt 6.5 or later. Run the commands below from the repository root. Builds and tests require no account or wallet credentials.

## Arch Linux

For a downloaded archive, install the runtime libraries and run `./pmarbitrage` from the extracted directory.

```sh
sudo pacman -S --needed qt6-base qt6-declarative qt6-websockets qt6-svg
```

For Chinese text, install `noto-fonts-cjk` if needed. Run `./register-icon.sh` to add an application menu entry.

To build and test from source, also install the development tools.

```sh
sudo pacman -S --needed base-devel cmake ninja python noto-fonts ttf-hack
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
./build/pmarbitrage
```

For a release archive run `bash packaging/arch.sh`. Trading on Arch additionally uses `uv`, `libsecret` and an unlocked Secret Service keyring. Choose **Install trading module** in Settings. The isolated SDK environment lives under `$XDG_DATA_HOME/polybook` (normally `~/.local/share/polybook`).

## Windows and macOS

Use a native machine with Python 3.13, CMake and Visual Studio 2022 with the C++ desktop workload or Xcode with the command line tools. The packaging script downloads Qt and builds an isolated worker with the Polymarket SDK.

```sh
python -m pip install aqtinstall==3.3.0
python packaging/desktop.py
```

Use `python3` on macOS if required. The package goes into `release/`. Keep the worker and Qt libraries with the application. The Windows build is unsigned. The macOS build uses an ad hoc signature and has no Apple notarization.

## Wallet and orders

Viewing public markets requires no key. For trading, use an existing Polymarket wallet and an authorized signer. Saved keys use Secret Service, Windows Credential Manager or macOS Keychain. If storage fails, the session keeps the key in memory until sign-out or exit. Never put a key into a source file, issue, build log or CI secret.

The scanner counts trades across both outcomes in the 20 minutes before each scan. A trade minimum of zero skips the trade feed. The spread is the difference between the best ask and the best bid, expressed as a percentage of the best bid.

**Order value** is the original share count multiplied by the limit price. After a partial fill, **Open value** shows the unfilled shares at that same price. Both figures are in pUSD before fees.

Editing an order cancels it and places a replacement. A replacement can fail after cancellation. Closing the app leaves open orders on the exchange. If a submission has an unknown result, check orders and fills on Polymarket before retrying.
