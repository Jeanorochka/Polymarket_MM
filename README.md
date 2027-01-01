# Polymarket_MM

**English** · [Русский](README.ru.md) · [简体中文](README.zh-CN.md)

Paste a Polymarket link and pick an outcome. Add a second link to compare two markets.

[Download a release](https://github.com/Jeanorochka/Polymarket_MM/releases/latest) · [Build from source](docs/BUILD.md)

## One order book or multiple windows

**To keep just one book**, click the eye in the top-right corner of the **Main** tab. This hides the second book, the log spread chart and both correlation readings. Click again to bring them back.

In this mode, the **0/30** button opens the current book in a separate window. Open up to **30 additional windows**, each with its own market and outcome.

Each book has its own **trade tape**. The eye keeps tape A visible. A separate window follows its own selected outcome. Green rows show buys and red rows show sells for the selected outcome. Times are local. Click **Ⅱ** or scroll to inspect a trade, then click **▷** to return to the latest trades. The book keeps updating during a pause.

![Order book A and the trade tape in single-book mode with sample data](docs/tape-en.png)

<details>
<summary>Main window and two separate order books</summary>

![One book in the main window and two separate windows with sample data](docs/books-en.png)

</details>

<details>
<summary>Two books with log spread, live correlation and historical correlation</summary>

![Two markets side by side with sample data](docs/pair-en.png)

</details>

## Spread scanner

The scanner ranks up to 10 markets by the gap between the best bid and ask, widest first. The spread is expressed as a percentage of the best bid.

- The default filters allow spreads **up to 30%** and require **at least 5 trades in the last 20 minutes** across both outcomes combined.
- Change either filter and click **Apply**. Set the minimum trade count to **0** to disable that filter.

Click **A** or **B** to load an outcome into either book. In single-book mode, click **↗** to open it in a new window. Copy one market link or all links at once.

![Scanner results with filters and market links using sample data](docs/scanner-en.png)

## Getting started

| System | Getting started |
| --- | --- |
| Windows x64 | Extract the ZIP and open `pmarbitrage.exe`. |
| macOS | Choose the Apple Silicon or Intel DMG. Drag **PM Arbitrage** to Applications. |
| Arch Linux x86_64 | [Install Qt](docs/BUILD.md#arch-linux), unpack the archive and run `./pmarbitrage`. |

Use the gear to switch languages.

No wallet is needed to view markets. With trading enabled, **Confirm buy** and **Confirm sell** submit real orders immediately. Never share a private key or enter a seed phrase.

Independent desktop client. Windows builds are unsigned. macOS builds are signed ad hoc and are not notarized by Apple.
