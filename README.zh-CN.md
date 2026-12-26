# Polymarket_MM

[English](README.md) · [Русский](README.ru.md) · **简体中文**

粘贴两个 Polymarket 链接并选择预测结果，即可对比实时订单簿、当前和历史相关系数以及对数价差。**扫描器**按价差从大到小列出最多十个市场。你可以设置价差上限和最近 20 分钟的最低成交笔数。

[下载最新版本](https://github.com/Jeanorochka/Polymarket_MM/releases/latest) · [从源码构建](docs/BUILD.md)

![两个订单簿及对比图表，使用模拟数据](docs/pair-zh-CN.png)

| 系统 | 启动方式 |
| --- | --- |
| Windows x64 | 解压 ZIP 文件，打开 `pmarbitrage.exe`。 |
| macOS | 选择适用于 Apple Silicon 或 Intel 的 DMG，将 **PM Arbitrage** 拖到“应用程序”文件夹。 |
| Arch Linux x86_64 | [安装 Qt](docs/BUILD.md#arch-linux)，解压后运行 `./pmarbitrage`。 |

点击齿轮图标可切换语言。点击眼睛图标隐藏对比面板后，最多可以再打开 30 个独立的订单簿窗口。

查看行情无需连接钱包。启用交易后，点击**确认买入**或**确认卖出**会立即提交真实订单。请勿向任何人透露私钥，也不要输入助记词。

本应用是独立开发的第三方客户端。Windows 版本未签名，macOS 版本使用临时签名，未经 Apple 公证。
