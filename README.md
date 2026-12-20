# FolderPreview

Windows x64 文件夹大小预览扩展。已在 Windows 11 build 26300 的资源管理器原生预览窗格中验证普通文件夹的显示和切换。

## 使用方法

安装后，在资源管理器按 Alt + P 打开预览窗格，选中普通文件夹即可查看递归大小、文件数和子文件夹数。切换选择时窗格随之更新。

### 预览窗格

预览内容直接铺在窗格上，使用系统文件夹图标，跟随 Windows 应用颜色设置，显示目录名、总大小、文件数、子文件夹数和扫描状态。空间占用按第一层子目录的递归字节数排序，根据窗格高度动态显示，优先留出未计入项的说明空间。其余目录和本层文件合并为“其他”。只有本层文件占用空间时单列“本层文件”。扫描中数据为阶段性结果。高度不足时会合并小项或隐藏图表，空目录不显示占用条。

- 顶部两列显示文件夹名、总大小、文件数和子文件夹数。每个目录的条长和百分比均以整个选中目录为基准，条内颜色与下方扩展名图例对应。目录“其他”按剩余字节的实际类型分色。放不下图例时使用单色条。扫描线程只为当前子树和排名前 32 的子树保留扩展名汇总。
- 子文件夹旁的“空”仅在有空子目录时显示。空目录指成功枚举后没有任何条目的子目录，不含选中目录本身。零字节文件、隐藏项、链接和下级目录都使所在目录非空。文件类型行显示文件数，零字节文件也计入；较窄时隐藏百分比。
- 预览出现后约 55 毫秒才提交后台扫描。此前切走不会启动扫描，启动后切走会请求取消。没有新结果时跳过重绘。
- 文件类型按整个目录树的逻辑字节数排序，最多展示前四种及“其他”，百分比独立取整。取最后一个点后的后缀，忽略大小写（如 .tar.gz 归入 .gz），README 和 .gitignore 归入“无扩展名”。复用同一次枚举，不打开文件、不识别内容，内存随不同扩展名数量增长。窗格过小时隐藏此图。
- 统计复用深度优先遍历，在每个一级子树结束时计算字节增量，保留最多 32 个最大项，不为图表重新扫描。
- 从旧版升级时，使用原安装目录。同一版本使用固定 DLL 文件名。若预览宿主仍在占用 DLL，先关闭预览窗格，待宿主退出后再安装。

## 稳定性测试

[实测结果、失败记录和复跑方法](validation/README.md)涵盖真实资源管理器、多个标签页、快速切换以及预览对象释放。更新前请先关闭使用中的预览窗格，避免强制退出共享宿主。若旧窗口在宿主重启后一直空白，可先在新窗口打开同一目录验证。

## 性能测量

`benchmark.cpp` 是独立的本地测量工具，默认不随安装包构建。传入目录绝对路径，连续扫描 7 次，再使用最后一份统计数据，在两种尺寸的内存位图上分别绘制 200 次。报告扫描中位数、绘制中位数和第 95 百分位数。未清空文件系统缓存，耗时不包含资源管理器启动、COM 激活、窗口合成和实际屏幕刷新。

## 免安装测试

双击 `dist\PreviewTest.exe` 选择文件夹，或将文件夹拖到这个 EXE 上。它使用和 DLL 相同的组件代码，在独立窗口显示一次扫描结果。关闭窗口即退出，无需安装，不跟随资源管理器选择。

大小是目录项的逻辑字节数，按路径计算，硬链接会重复计入。隐藏项会计入。目录联接和符号链接不跟随，避免重复计算或越过选定目录。它们与其他重解析点（如部分云文件）分别计数，只有读取失败才显示警告。窗格会按剩余高度列出最多 5 个未计入的项目，优先显示读取失败的路径。每项注明原因，例如目录联接、符号链接或无权访问。路径相对于所选目录，长路径优先保留末尾。跳过的目录不计入文件夹数。扫描中目录变化可能影响结果。没有索引、常驻服务、注入或第三方加速。取消是协作式的，无法立即打断阻塞的系统调用。

## 开发与复现

在安装了 Visual Studio 2022 C++ 桌面开发组件、Windows SDK、CMake 和 Inno Setup 6 的机器上，用 PowerShell 执行 `.\build.ps1`。仅编译和测试可使用以下命令。

~~~powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
~~~

- `scan.h` 使用 Win32 枚举和迭代遍历，约每 100 ms 发布一次进度。
- `preview.cpp` 提供 IPreviewHandler、IInitializeWithItem、IInitializeWithFile 和预览外观接口。线程池回调持有 DLL 引用，任务各自保存结果，不跨线程访问窗口。Unload 或窗口销毁时请求停止。
- `strings.rc` 内置简体中文和英文。数字单位由 Windows 格式化。
- `tests.cpp` 直接加载 DLL，验证中文路径、缺失目录、已取消任务、30 次快速加载卸载、显示结果和最终可卸载状态。
- `viewer.cpp` 提供独立测试窗口。单独运行成功不能证明 Explorer 能激活组件。

## 实验安装包

`dist\FolderPreview-0.1.0-x64.exe` 只为当前用户注册 Directory 预览处理程序和系统 prevhost AppID。尚未签名。其他处理程序占用 Directory 或 Folder 位置时拒绝安装。使用 Windows 已安装的应用卸载。静默测试命令如下。

~~~powershell
$exe = '.\dist\FolderPreview-0.1.0-x64.exe'
$flags = '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART'
(Start-Process $exe -ArgumentList $flags -WindowStyle Hidden -PassThru -Wait).ExitCode
# 仅在安装成功后执行，传入真实文件夹绝对路径
.\build\Release\probe.exe "$PWD"
$uninstall = "$env:LOCALAPPDATA\Programs\FolderPreview\unins000.exe"
(Start-Process $uninstall -ArgumentList $flags -WindowStyle Hidden -PassThru -Wait).ExitCode
~~~

### 0.1.0 初版验证记录

在新开的资源管理器窗口依次选中 A、B、A，原生窗格分别显示 3.00 KB（2 文件、1 子目录）、0 字节（空目录）、3.00 KB。UI Automation 确认 FolderPreview.Panel 和结果文本同属 prevhost.exe。该进程加载的 C:\Application\FolderPreview\FolderPreview-0.1.0.dll 与本地 Release 构建的 SHA-256 一致。

早期临时安装时曾显示“没有预览”，独立探针通过 CLSCTX_LOCAL_SERVER 激活返回 0x80040154。后续原生窗格正常工作时，探针的关联查询仍返回 0x80070483。两次环境差异的原因尚未确定。探针只诊断调用进程所见的关联和 COM 激活状态，验收应检查 Explorer 窗格实际内容。

早期临时安装和卸载退出码均为 0。模拟冲突时安装退出码 7，原值不变。未测试 Windows 10、系统级安装或 WinGet 发布。

发布前仍需验证大目录扫描中切换及关闭时的取消、升级和卸载。安装 AppId 固定为 FolderPreview.6C3E17B9。确认发布者、许可证和托管地址后，才可用固定版本 URL 和 SHA256 生成 WinGet 清单。
