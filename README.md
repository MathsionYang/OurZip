# OurZip

OurZip 是一个基于 Qt5 的 Windows 桌面压缩工具，面向需要批量处理文件夹、自动分卷和统一解压 ZIP 文件的场景。它提供图形化界面，可以递归扫描目录，将文件按设定大小拆分成多个 ZIP 压缩包，也可以递归查找目录中的 ZIP 文件并解压到指定位置。

## 界面预览

![压缩界面](zip.png)

![解压界面](unzip.png)

## 功能特性

- 递归压缩文件夹内的所有文件和子目录。
- 按指定大小自动分卷，生成形如 `name_part001.zip`、`name_part002.zip` 的压缩包。
- 支持设置压缩包前缀、单包大小和并行压缩包数量。
- 支持 `Fast`、`Balanced`、`Store only` 三种压缩策略。
- 支持压缩密码和解压密码。
- 支持递归扫描目录中的 ZIP 文件并批量解压。
- 提供进度条、状态提示、运行日志和取消操作。
- 程序目录存在 `7z.exe` 时会优先使用 7-Zip；否则使用内置 QuaZip 实现压缩与解压。

## 界面说明

主界面包含两个主要页签：

- 压缩：选择源文件夹和输出文件夹，设置分卷大小、压缩策略、并行数量和可选密码，然后开始生成 ZIP 分卷。
- 解压：选择包含 ZIP 文件的目录和目标输出目录，填写可选密码后批量解压。

底部日志区域会显示处理过程、生成文件、错误信息和取消状态，便于确认当前任务进度。

## 构建

项目使用 CMake 构建，依赖 Qt5 Widgets，并内置 zlib 与 QuaZip 源码。

```powershell
cmake -S . -B build
cmake --build build --config Release --target OurZip
```

构建完成后，可执行文件位于：

```text
build/Release/OurZip.exe
```

## 测试

项目包含一个基础烟雾测试目标，用于验证分卷压缩、递归解压和密码场景。

```powershell
cmake --build build --config Release --target OurZipSmokeTest
.\build\Release\OurZipSmokeTest.exe
```

## 可选 7-Zip 支持

如果需要优先使用 7-Zip 引擎，请将 `7z.exe` 放在 `OurZip.exe` 所在目录。程序启动压缩或解压任务时会自动检测该文件：

- 检测到 `7z.exe`：优先使用 7-Zip。
- 未检测到 `7z.exe`：使用内置 QuaZip。

## 目录结构

```text
src/                  应用窗口、任务调度和压缩解压逻辑
ui/                   Qt Designer 界面文件
resources/            qrc 资源和样式表
tests/                烟雾测试
third_party/          zlib 与 QuaZip 第三方源码
```
