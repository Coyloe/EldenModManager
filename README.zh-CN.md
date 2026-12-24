<div align="center">

<img src="docs/banner.png" alt="Elden Mod Manager" width="100%">

<br>

[English](README.md) &nbsp;·&nbsp; [Türkçe](README.tr.md) &nbsp;·&nbsp; **简体中文**

**在一个窗口里安装和整理模组、保护存档并启动游戏。**

### [⬇&nbsp; 下载 Windows 版](https://github.com/Coyloe/EldenModManager/releases/latest)

[功能](#功能) &nbsp;·&nbsp; [截图](#截图) &nbsp;·&nbsp; [开始使用](#开始使用) &nbsp;·&nbsp; [版本区别](#版本区别) &nbsp;·&nbsp; [从源码构建](#从源码构建)

<br>

<img src="docs/screenshots/my-mods.png" alt="“我的模组”页" width="92%">

</div>

<br>

> [!WARNING]
> **模组只能用于离线游戏。** 使用模组、给予的物品或编辑过的存档时，绝对不要连接官方在线服务器，否则可能被封号。开始之前请先备份存档。

程序界面支持简体中文：打开 **Settings**，在 **Dil / Language / 语言** 中选择“简体中文”，立即生效。

## 功能

<table>
<tr>
<td width="50%" valign="top">

### 📦 模组
- 可拖入 `.dll`、`.exe`、`.zip`、`.7z`、`.rar` 文件或文件夹
- 一键开启或关闭；移除的文件会进入回收站
- 加载顺序决定哪个模组优先
- **合并模组**：合并修改了相同游戏数据（`regulation.bin`）、文本、动作、菜单或特效的模组
- 文件包里有多个版本时，可以选择安装哪一个
- 更新后可以换回之前的版本
- 支持 Item and Enemy Randomizer 和 Fog Gate Randomizer（不附带）
- 搜索、收藏、文件夹、备注和**配置方案**
- 把所有模组备份到一个 zip 文件

</td>
<td width="50%" valign="top">

### 🔍 查看
- 用 **3D 视图**查看模组更改的装备，并列出**修改内容**
- 显示模组 Nexus 页面上的图片和说明
- 游戏更新后，首次启动前会提醒
- 查看两个模组同时修改了哪些文件，并可单独关闭某个文件
- 需要独立存档的模组可以使用单独的存档文件
- **外部模组**：找出用其他方式安装的模组，并提醒无法正常工作的配置

</td>
</tr>
<tr>
<td valign="top">

### 🩺 崩溃
- **查找崩溃**：关闭一半模组，询问结果，反复进行，直到找出可疑的模组
- 在可以判断时，指出崩溃时正在运行哪个 DLL 模组的代码
- 查看上次游戏的**日志**，并用简单的文字说明 DLL 模组为什么没有加载
- **报告问题**：在桌面生成一份报告，其中的 Windows 用户名和 Steam ID 会被去掉

</td>
<td valign="top">

### 💾 存档
- 手动备份，或每次启动游戏时自动备份
- 可恢复任意备份；恢复前会先保留当前存档
- 编辑卢恩和属性值，等级会自动计算
- 在存档位之间复制、移动或删除角色
- 从另一个存档文件导入角色

</td>
</tr>
<tr>
<td valign="top">

### 🎒 物品和联机
- 给角色发送武器、防具、护符、道具和战灰（仅限离线）
- 设置 Seamless Co-op 的密码、规则和难度缩放；一键**启动联机**
- 联机使用单独的模组列表，并可用邀请码和朋友比对版本和模组
- Seamless Co-op 是独立的模组，**不附带**在本程序中

</td>
<td valign="top">

### ▶️ 游戏
- 一键安装加载器，附三步指南
- 使用模组时关闭 Easy Anti-Cheat，在线游戏时再开启
- 启动和关闭游戏；需要时会打开 Steam
- 支持英语、土耳其语和简体中文；可调整文字大小和窗口行为
- 模组、设置和存档的还原点；游戏记录

</td>
</tr>
</table>

## 截图

截图为英文界面。

<table>
<tr>
<td width="50%"><img src="docs/screenshots/give-items.png" alt="给予物品"><p align="center"><b>给予物品</b></p></td>
<td width="50%"><img src="docs/screenshots/saves.png" alt="存档"><p align="center"><b>存档备份</b></p></td>
</tr>
<tr>
<td><img src="docs/screenshots/external-mods.png" alt="外部模组"><p align="center"><b>外部模组</b></p></td>
<td><img src="docs/screenshots/settings.png" alt="设置"><p align="center"><b>设置</b></p></td>
</tr>
</table>

## 开始使用

1. 从[最新版本](https://github.com/Coyloe/EldenModManager/releases/latest)下载 `EldenModManager-Setup.exe` 并运行。
2. 如果没有自动找到 ELDEN RING 的 `Game` 文件夹，请手动选择。
3. 安装加载器，添加模组，关闭 Easy Anti-Cheat，然后点击**启动游戏**。

需要 Windows 和 Steam 版 ELDEN RING（艾尔登法环）。

<details>
<summary><b>Windows SmartScreen 弹出警告</b></summary>
<br>
本程序没有代码签名，所以首次运行时 Windows 可能会发出警告。全部源代码都在这个仓库里。
</details>

<details>
<summary><b>怎样恢复在线游戏？</b></summary>
<br>
用“反作弊”开关重新开启 Easy Anti-Cheat，模组随即停用。不要带着编辑过的存档或给予的物品上线。
</details>

## 版本区别

| | GitHub 版 | Nexus Mods 版 |
|---|:---:|:---:|
| 上面的全部功能 | ✅ | ✅ *（不显示模组页面的图片）* |
| 检查模组（Nexus 和 GitHub）和管理器的更新 | ✅ | — |
| Nexus Mods 上的 **Mod Manager Download** 按钮（使用你自己的 API 密钥） | ✅ | — |
| 替你下载和更新 Seamless Co-op | ✅ | — *（只打开它的页面）* |
| 联网 | 仅用于以上几项 | 从不联网 |

## 从源码构建

需要 Visual Studio 2022 生成工具（C++）、CMake 和 Rust（`cargo`，用于部分设置页面）。

```powershell
cmake -S . -B build
cmake --build build --config Release
```

安装程序会生成在 `build\Release\EldenModManager-Setup.exe`。要构建 Nexus 版，请在第一条命令中加上 `-DEMM_OFFLINE=ON`。

## 验证下载的文件

由 GitHub 构建的版本带有公开证明，说明安装程序来自这份源代码，而不是某个人的电脑。安装
[GitHub CLI](https://cli.github.com/) 后运行：

```
gh attestation verify EldenModManager-Setup.exe --repo Coyloe/EldenModManager
```

下载页面上的 `SHA256SUMS.txt` 也列出了文件的校验值。如果加载器或 EAC 开关文件不是随程序附带的那一份，管理器会拒绝把它复制到游戏中。请只从本页面或 Nexus 页面下载，并且只安装来源可信的模组：模组也是在你电脑上运行的程序。

## 许可证

GNU 通用公共许可证 v3.0（见 [`LICENSE`](LICENSE)），不提供任何担保。附带的第三方内容沿用各自的许可证，列在 [`THIRD-PARTY-NOTICES.txt`](THIRD-PARTY-NOTICES.txt) 中。

---

<div align="center">
<sub>非官方爱好者项目，与 FromSoftware 和 Bandai Namco 没有关联，也未获其认可。ELDEN RING 是其所有者的商标。</sub>
</div>
