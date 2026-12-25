# Flash Browser

一个面向老式 Flash 网页与本地 `.swf` 影片的 Windows 桌面浏览器。

界面使用 HTML/CSS 绘制，核心逻辑由 Rust 实现，Qt WebEngine 5.15.2（Chromium 83）通过 C++ 桥接保留，用于原生加载 Pepper Flash 插件。未检测到原生 Flash 时，自动使用内置 Ruffle 模拟器播放。

## 功能

- 多标签页、前进/后退、刷新、停止、主页
- 地址栏智能识别网址并支持搜索引擎（Bing / 百度 / Google）
- 支持原生 Pepper Flash（`pepflashplayer.dll` / `pepflashplayer64_*.dll`）
- 内置 Ruffle（离线资源），无原生 Flash 时自动接管 Flash 内容
- 本地与远程 `.swf` / `.flv` 代理加载与独立播放器
- 深色 / 浅色 / 跟随系统主题
- 自定义无边框窗口、圆角与拖拽缩放
- 高 DPI 适配（PassThrough 缩放策略）
- 关闭标签页或窗口时自动停止并静音页面

## 技术栈

- **Rust**：主程序、本地 HTTP 资源服务、搜索与 URL 解析、Flash 探测、Ruffle 注入
- **C++ / Qt WebEngine 5.15.2**：窗口与浏览器 UI、原生 Pepper Flash 支持（通过 C FFI 调用 Rust）
- **HTML / CSS / JavaScript**：浏览器顶部栏、主页与 Flash 播放器页面（`assets/`）

## 项目结构

```
src/                 Rust 主程序与核心逻辑
  main.rs            入口、初始化与 FFI 启动 Qt
  server.rs          本地静态资源与 SWF 代理服务
  flash.rs           Pepper Flash 查找、版本与位数检测
  search.rs          搜索引擎与 URL 判断
  ruffle.rs          Ruffle 注入脚本
  paths.rs           程序/资源根目录定位
cpp/                 Qt WebEngine C++ 桥接层
  chrome_bridge.h    QWebChannel 桥接对象
  qt_shell.cpp       窗口、标签页、菜单与浏览器逻辑
assets/              前端页面与 Ruffle 资源
  ui/                浏览器顶栏 HTML/CSS/JS
  home.html          主页
  viewer.html        SWF 播放器
  ruffle/            内置 Ruffle 资源
pepperflash/         放置原生 Flash 插件
build.rs             C++ 编译与 Qt moc 调用脚本
run.bat              启动脚本
```

## 构建环境

- Windows 10/11 x64
- Rust stable（MSVC 工具链）
- Visual Studio 2022 Build Tools（MSVC C++）
- Qt 5.15.2 MSVC2019 64-bit，需包含：
  - `qtbase`
  - `qtwebengine`
  - `qtwebchannel`
  - `qtdeclarative`
  - `qtlocation`（提供 `Qt5Positioning.dll`）
  - `qtsvg`、`qttools`、`qttranslations`

默认就会在 `D:\Qt\5.15.2\msvc2019_64` 或 `C:\Qt\5.15.2\msvc2019_64` 下查找 Qt；也可以通过环境变量 `QTDIR` 指定。

## 运行

直接双击 `run.bat`，或：

```bat
set QTDIR=D:\Qt\5.15.2\msvc2019_64
set PATH=%QTDIR%\bin;%PATH%
cargo run --release
```

运行测试：

```bat
cargo test
```

## 使用原生 Pepper Flash

将 64 位 `pepflashplayer.dll`（例如 `pepflashplayer64_34_0_0_376.dll`）放入 `pepperflash\` 目录后重启浏览器。

也可通过环境变量 `FLASH_PEPPER_DLL` 指向任意 DLL 路径。浏览器会按以下顺序查找：

1. `FLASH_PEPPER_DLL`
2. 程序目录 `pepperflash\`
3. 本地 Chrome / Chromium / Edge / Adobe Flash 目录

若没有可用的原生 Flash，会自动使用内置 Ruffle 模拟；也可以在右上角菜单中手动切换。

## 界面说明

- 地址栏输入网址直接打开；输入普通文字使用当前搜索引擎搜索
- 支持 `Ctrl+T` 新建标签页、`Ctrl+W` 关闭标签页、`Ctrl+L` 定位地址栏、`Ctrl+O` 打开文件
- 右上角菜单可切换搜索引擎、主题与 Ruffle 开关

## 许可证

[MIT](LICENSE)

内置 Ruffle 资源遵循其原有 MIT / Apache-2.0 许可证，详见 `assets/ruffle/`。
