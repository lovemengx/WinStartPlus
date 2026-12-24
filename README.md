# WinStartPlus

在 Windows 11 的开始菜单里，把常用软件排成 Windows 10 风格的磁贴。你可以把办公、开发和娱乐软件分开放，自己决定每行放多少个、图标有多大。按 Win 键照常打开菜单，搜索、账户和电源按钮仍由 Windows 提供。

**[下载 WinStartPlus v0.5.16](https://github.com/lovemengx/WinStartPlus/releases/download/v0.5.16/WinStartPlus.exe)** · [查看所有版本和校验值](https://github.com/lovemengx/WinStartPlus/releases)

适用于 Windows 11 x64 新版开始菜单。v0.5.16 是预览版，EXE 未使用代码签名证书签名。程序依赖 Windows 内部的 XAML 控件，系统更新、显示缩放和多屏环境可能影响兼容性。

## 本次更新 · v0.5.16

- 托盘菜单新增“检查新版本”。发现新版时可直接查看更新内容，已是最新版或检查失败时会收到托盘通知。
- 拖动整组时显示组名和图标数量，并高亮预览新位置。在有效位置松手才会调整顺序，移出有效区域松手或按 Esc 可取消。
- 自动删除没有图标的无名分组。已命名的空组和仍有图标的无名组都会保留。

## 第一次使用

1. 把下载的 `WinStartPlus.exe` 放到一个长期保留的文件夹。双击运行即可，无需安装或管理员权限。
2. 将鼠标悬停在托盘图标上，确认提示中显示“原生增强已启用”，再按 Win 键。正常宽度下，底栏中央会显示 WinStartPlus 和当前版本号。
3. 右键单击托盘图标，勾选“登录时启动”即可在下次登录时自动运行。若 Windows 已禁用此项，请按提示在系统设置中启用 WinStartPlus。从托盘退出后，登录启动设置会保留。

从 StartPlus 升级时，请先关闭旧版的登录启动并退出旧版。想沿用分组，可在首次运行新版前将 `%LOCALAPPDATA%\StartPlus\layout.json` 复制到 `%LOCALAPPDATA%\WinStartPlus\` 目录，保留原文件。需要自动启动时，在新版托盘菜单中重新勾选。

## 整理应用

首次运行时，如果没有保存过布局，程序会在固定列表加载后创建“默认分组”，优先放入一个普通应用。主动删除最后一个分组后，重启会保留你的选择。

| 想做什么 | 怎么操作 |
| --- | --- |
| 添加或移除应用 | 沿用 Windows 的“固定到开始”和“取消固定”。新应用出现在最下方的细线下面，全部归组后细线消失。 |
| 应用右键菜单 | 按管理员运行、文件和图标位置、固定操作、卸载软件分组，只显示可用项。 |
| 定位文件 | “打开文件所在位置”会在资源管理器中选中应用的实际目标文件。“打开图标所在位置”会选中开始菜单中的快捷方式（`.lnk`）。 |
| 默认以管理员身份运行 | 右键点击支持管理员运行的应用，勾选“默认以管理员身份运行”。磁贴右下角会出现空心盾牌。单击该磁贴时，开始菜单会先收起，随后 Windows 按系统设置请求授权。取消勾选可恢复普通启动。此设置按应用保存，不改变快捷方式。 |
| 创建分组 | 把下方图标拖入上方分组即可加入，拖到分隔线或提示文字上即可新建分组。也可拖到两组之间或磁贴下方的空白处。将鼠标移到空白标题处，点击“命名组”，输入组名后按回车。 |
| 移动或删除整组 | 鼠标移到组名上，拖动右侧双横线，移到其他组标题、组间边界或末组下方。看到整组高亮预览后松手即可调整顺序，移出有效位置或按 Esc 可取消。点击垃圾桶可删除分组，应用会移到底部，仍然保持固定。没有名称且没有图标的分组会自动删除，有名称的空组会保留。 |
| 折叠分组或改名 | 右键点击标题选择操作。也可以单击标题改名，按 Esc 取消。 |
| 移动应用 | 拖到另一块磁贴的左边或右边，看到插入线后松手。拖到组名或行尾空白处可加入该组，满行自动换行。 |
| 整理文件夹 | 将应用拖到另一个应用正中央创建文件夹。拖到已有文件夹中央，等磁贴略微放大后松手即可加入。 |

## 调整外观

磁贴左右间距为 2 个逻辑像素，上下间距为 4 个逻辑像素。实际显示随系统缩放变化。

- **菜单宽高**　拖动边框或四角。最小可缩到一次显示一块磁贴，用滚轮浏览其余应用。极窄时搜索栏变成图标，底栏在空间足够时显示简短更新提醒，空间不足时仅保留账户和电源，拉宽后自动恢复。
- **图标和磁贴大小**　右键点击磁贴区空白处，拖动两个滑块实时预览，松手保存。100% 缩放时，图标可选 12–64 像素，磁贴可选 32–160 像素。若提示“已限制”，请调大磁贴以容纳图标和文字。
- **应用名称**　在同一菜单中切换“显示图标文字”。开启时名称居中显示在磁贴底部。

## 本机数据

- 程序在当前用户的 `%LOCALAPPDATA%\WinStartPlus` 目录中释放随 EXE 一起发布的界面 DLL，并在 `layout.json` 中保存本地布局。文件内含应用标识和可能包含用户名的路径，请勿公开分享。
- 程序会在启动、开始菜单宿主重启和程序退出时清理旧版 DLL。退出时先撤销界面改动，再尝试删除当前 DLL。Windows 仍在使用的文件会暂时保留，同一版本再次启动时可直接复用。清理不会改动 `layout.json`。
- 退出时，如果仍有 DLL 被占用（包括当前版本）且未启用登录启动，程序会尝试登记一次性的登录清理任务。下次登录时只执行 `WinStartPlus.exe --cleanup-dlls`，不打开托盘或启用增强。已启用登录启动时，由正常启动流程清理。也可以手动运行该命令。命令行退出（`WinStartPlus.exe --exit`）和该清理命令都不会重启开始菜单宿主。
- 选择“退出并清理”或自动升级重启时，如果当前会话的开始菜单宿主仍加载着 WinStartPlus 的 DLL，程序会结束该宿主，由 Windows 重新启动，再尝试清理。开始菜单会短暂中断，分组和登录启动设置保留。
- 如果需要完全移除程序，先关闭登录启动并退出，注销后重新登录，再删除 EXE 和上述目录。删除目录前请备份需要保留的布局。
- 预览版使用 Windows XAML 诊断接口。Windows 更新可能改变内部控件结构。遇到异常请先在托盘选择退出，再重新打开开始菜单。若仍异常，注销并重新登录可重新初始化桌面。
- 支持 `WinStartPlus.exe --exit` 退出当前实例。

## 软件升级

从 v0.5.10 或更早版本升级时，需要先手动替换一次程序。v0.5.11 起，正常启动后自动检查 [GitHub Releases](https://github.com/lovemengx/WinStartPlus/releases)，之后每小时检查一次，包括已发布的预览版。检查只请求公开的版本信息，不上传本地布局或应用列表。自动检查失败时保留上次结果，等下一轮定时检查。

右键单击托盘图标，选择“检查新版本”即可手动检查。发现新版时会直接显示更新内容，点击“立即更新”才会下载。已是最新版或检查失败时，托盘会显示通知。

1. 有新版时，点击开始菜单底栏带下划线的“有新版本可升级”。菜单收起后，更新窗口会按从新到旧的顺序列出未安装版本的更新内容。
2. 选择“暂不更新”可保留提醒。选择“立即更新”后，程序在后台下载最新版。手动打开开始菜单即可在原来的位置查看目标版本和进度条。
3. 程序核验下载文件的 SHA-256、产品、架构和版本，在原位置替换并重启。升级成功只显示托盘通知。若无法确认旧组件已释放或新版启动失败，程序会尝试恢复旧版。目录不可写时，请手动升级。

**手动升级**　右键点击托盘图标并退出程序，用下载的新版替换原来的 `WinStartPlus.exe`，再双击运行。原有布局会自动保留。

## 实现原理

Windows 负责维护固定项和文件夹成员。WinStartPlus 在原生固定区里重新排列已有控件，叠加分组标题和拖放区域。退出时，程序撤销界面改动，用户在 Windows 中做过的固定、取消固定和文件夹操作仍然保留。

[查看原尺寸示意图](assets/how-it-works.svg) · 沿中间的 ①–⑤ 从上往下读。箭头表示操作或数据流向，文件路径相对于 [src/](src/)。

![托盘程序通过 XAML 诊断接口连接开始菜单宿主，界面会话同步固定列表、合并本地布局并排列原生控件](assets/how-it-works.svg)

### 从启动到显示

1. **连接宿主。** [build.ps1](build.ps1) 编译界面 DLL，[winstartplus.rc](src/winstartplus.rc) 将它嵌入 EXE。[main.cpp](src/main.cpp) 启动后释放 DLL，核对开始菜单宿主身份，调用 `InitializeXamlDiagnosticsEx` 连接宿主。宿主重启后，托盘进程会重新连接。
2. **接管固定区的布局。** [entry.cpp](src/ui/entry.cpp) 观察 XAML 可视树，找到 `PinnedList` 后切回宿主 UI 线程。[session.cpp](src/ui/session.cpp) 创建并初始化界面会话，读取布局、安装事件处理器并恢复当前显示器的菜单尺寸。[session.h](src/ui/session.h) 声明各界面文件共用的 `Session` 状态和方法。
3. **等待固定项稳定。** [synchronization.cpp](src/ui/synchronization.cpp) 定时调用 [pin-snapshot.h](src/ui/pin-snapshot.h) 采集固定项，再由 [pin-sync.h](src/core/pin-sync.h) 判断列表是否稳定。缩放或拖放时某些控件会暂时消失，过早保存会丢失它们原来的分组。
4. **合并布局。** [layout.h](src/core/layout.h) 的 `reconcile` 将系统固定项与本地分组对应起来。[grid.h](src/core/grid.h) 计算每组的位置和拖放落点。[settings.h](src/storage/settings.h) 先写临时文件，再替换 `layout.json`。
5. **更新原生界面。** [render.cpp](src/ui/render.cpp) 根据可用宽度生成 `GridPlan`，用同一套坐标安排磁贴和拖放区域。[tiles.cpp](src/ui/tiles.cpp) 调整图标与文字，[xaml.h](src/ui/xaml.h) 记录被修改的属性，供会话退出时恢复。

### 从一次操作追到对应文件

| 操作 | 处理过程 |
| --- | --- |
| 拖动磁贴 | [drag-surface.cpp](src/ui/drag-surface.cpp) 计算移动预览，[reorder-motion.h](src/ui/reorder-motion.h) 播放位移动画。[drop.cpp](src/ui/drop.cpp) 在松手后提交分组变化。拖到磁贴中央时由 Windows 处理文件夹合并，随后重新同步。 |
| 调整菜单和分组 | [resize.cpp](src/ui/resize.cpp) 按 [panel.h](src/core/panel.h) 的边界规则调整窗口。[groups.cpp](src/ui/groups.cpp) 处理改名、折叠和整组移动。两者都通过会话保存布局。 |
| 右键与启动 | [folders.cpp](src/ui/folders.cpp) 根据 [app-menu.h](src/core/app-menu.h) 筛选和排列系统命令，加入定位目标和管理员复选框。[app-launch.cpp](src/ui/app-launch.cpp) 为已勾选的应用请求 Windows 管理员授权，普通单击沿用系统启动流程。 |
| 检查与安装升级 | [controller.cpp](src/update/controller.cpp) 调度 [network.cpp](src/update/network.cpp) 请求 Releases，由 [releases.cpp](src/update/releases.cpp) 筛选版本和整理说明。[appearance.cpp](src/ui/appearance.cpp) 读取托盘窗口上的更新状态并显示进度。点击提醒后，宿主通知托盘进程打开 [dialog.cpp](src/update/dialog.cpp) 中的对话框。确认后下载，由 [installer.cpp](src/update/installer.cpp) 校验、替换并重启。 |

## 构建与验证

在 Windows x64 安装 Visual Studio 2022 或更新版本的“使用 C++ 的桌面开发”工作负载，包含 MSVC x64、Windows SDK 10.0.26100.0 和 C++/WinRT。使用 PowerShell 7，若无法自动找到 Visual Studio，将 VSINSTALLDIR 指向其安装根目录。

```powershell
.\build.ps1 -Test
.\build.ps1
.\dist\WinStartPlus.exe
```

构建产物放在 build 和 dist 目录。设备不需要另装 Visual C++ 运行库。测试版未进行代码签名。

`.\build.ps1 -Test` 覆盖布局、配置读写、隔离的登录启动项和离线更新测试，不打开开始菜单。桌面测试会占用鼠标和键盘，更多验证步骤见[手动测试说明](tests/manual-checks.md)。

如需查看演示布局，先退出正在运行的实例，再执行 `.\dist\WinStartPlus.exe --preview`。演示模式不写入布局文件，也不检查更新，但使用的仍是当前账户的真实固定项。请使用测试账户验证文件夹和固定操作。
