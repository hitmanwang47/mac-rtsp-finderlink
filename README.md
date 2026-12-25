# RTSP 快捷方式生成器

一个纯 Win32/C++ 小工具：输入局域网设备的 MAC 地址、摄像头用户名和密码，选择 RTSP 链接预设，程序在本机所在的 IPv4 局域网中查找对应 IP，并在当前目录生成一个可直接打开的 `.url` Internet 快捷方式。

## 用途说明

1. 本工具用于在已知设备 MAC 地址、但不清楚其当前局域网 IP 的情况下，快速定位设备 IP，并按对应 RTSP 格式生成快捷方式。生成的 RTSP 链接可以交给 VLC、PotPlayer 等支持 RTSP 的播放器直接取流观看。能否成功取流还取决于摄像机是否已开启 RTSP、账号密码及通道参数是否正确，以及播放器与设备之间的网络是否可达。
2. `config.ini` 中的 RTSP 预设可以自行增删。不同品牌、型号、固件版本和通道的 RTSP 地址格式可能不同，请到各品牌官方网站的产品文档、开发文档或技术支持页面查询确认后再填写，不要仅依赖默认示例。

## 使用

1. 双击 `MAC_RTSP_Finder.exe`。
2. 在“RTSP 格式”下拉框中选择预设。程序每次启动都会读取 `config.ini`，默认优先选择“水星”，右侧同步显示当前格式和读取到的预设总数。
3. 输入 6 组十六进制 MAC 地址，冒号或连字符均可，例如 `00:00:00:00:00:00` 或 `00-00-00-00-00-00`；界面提示中的 `/` 仅用于分隔两种示例，不需要输入。
4. 输入用户名和密码；也可以点击三个输入框右侧的箭头，从 `history.csv` 重新读取并选择该输入框对应的历史值。
5. 点击“查找并生成”，或在输入框中按回车。
6. 查找成功后，当前目录会出现 `RTSP_<MAC去分隔符>.url`，例如 `RTSP_5CDE342DF4D4.url`，同时本次 MAC、用户名和密码会写入 `history.csv`。

生成的 `.url` 是标准 Internet Shortcut：

```ini
[InternetShortcut]
URL=rtsp://admin:test123@192.168.10.105:554/stream1&channel=1
```

普通字母、数字和 `-._~` 会原样写入。用户名或密码包含空格、`@`、`:`、`/`、`#`、`?`、中文等字符时，会按 RFC 3986 的 UTF-8 user-info 规则进行百分号编码，避免 RTSP URL 被错误解析。

同名快捷方式在再次生成时会被覆盖。密码会以明文形式保存在 `.url` 和 `history.csv` 中，历史下拉列表为了能够回填密码也会显示明文；请妥善保管这些文件。

## RTSP 预设

`config.ini` 与 `history.csv` 默认位于 `MAC_RTSP_Finder.exe` 所在目录，程序会同时读取启动时的当前目录作为快捷方式输出目录。若数据文件不存在，启动时会自动创建默认文件。

`config.ini` 顶部的 `default=` 指定默认预设；每个 `[名称]` 段是一条独立预设，段与段之间用空行隔开。值可以用 `url=`、`rtsp=` 或 `format=`，并必须包含 `[用户名]`、`[密码]`、`[ip]` 三个占位符：

```ini
default=水星

[水星]
url=rtsp://[用户名]:[密码]@[ip]:554/stream1&channel=1

[海康]
url=rtsp://[用户名]:[密码]@[ip]:554/Streaming/Channels/101
```

默认文件只启用“水星”，并附带注释掉的海康示例。把新段的注释符去掉即可增加选项；修改后重启程序生效。若 `default` 指向不存在的名称，会回退到“水星”，再回退到第一条有效预设。

## 历史信息

`history.csv` 是独立的三列 UTF-8 CSV（带 BOM，可用 Excel 编辑）：

```csv
mac,username,password
00:00:00:00:00:00,admin,test123
```

只有快捷方式成功生成后才会追加历史；完全相同的三元组会去重并移到最新位置。CSV 字段支持逗号、双引号和 UTF-8 中文，写入时按 RFC 4180 转义。三个箭头分别展示该列的去重值，最近使用的排在最前；每次点击都会重新读取 `history.csv`，因此程序运行期间手工修改 CSV 后也能立即在下拉列表中看到。

## 查找方式

- 支持冒号或连字符分隔的 6 字节 MAC；分隔符必须统一，十六进制大小写不敏感。
- 先检查是否是本机启用网卡的 MAC，再检查 Windows ARP 表，并通过 `SendARP` 验证缓存映射。
- 缓存中没有时，对本机所有启用的非回环 IPv4 网段发送小批量 UDP 探测，触发 Windows 的 ARP/邻居发现，再读取 ARP 表并核对目标 MAC。无需管理员权限，也不依赖目标设备响应 Ping。
- 每个网段最多扫描 `/22`（1,022 个主机地址）。如果接口网段更大，会扫描包含本机地址的那个 `/22` 范围。
- 目标设备必须与本机处于同一二层局域网。跨 VLAN、跨路由器或交换机开启客户端隔离时，普通 ARP 无法发现。

窗口固定显示启动时的当前目录；从资源管理器双击启动时就是 `.exe` 所在目录，从终端启动时就是终端当时的工作目录。

## 重新编译

环境：Windows PowerShell、Dev-Cpp 自带的 MinGW64（`g++`、`windres`）或其他兼容的 64 位 MinGW-w64 C++11 工具链。

```powershell
.\build.ps1
```

同时运行核心单元测试：

```powershell
.\build.ps1 -Test
```

也可以运行 `build.bat`。程序静态链接 GCC/C++ 运行库，生成的 `MAC_RTSP_Finder.exe` 只依赖 Windows 系统 DLL。

## 目录

- `MAC_RTSP_Finder.exe`：可执行程序
- `config.ini`：RTSP 格式预设
- `history.csv`：成功记录的历史 MAC、用户名和密码
- `source/main.cpp`：Win32 GUI
- `source/locator.cpp`、`source/locator.h`：MAC 解析、局域网定位、URL 与 `.url` 写入
- `source/config_history.cpp`、`source/config_history.h`：INI 预设、模板展开、CSV 历史读写与转义
- `source/tests/test_core.cpp`：核心单元测试
- `source/tests/search_smoke.cpp`：命令行定位冒烟测试
- `source/app.manifest`、`source/app.rc`、`source/app.ico`：DPI 感知、通用控件 6、图标和版本资源
- `source/tools/make_icon.ps1`：从矢量绘制逻辑重新生成多尺寸图标
