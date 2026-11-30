# Mania-Bongo-Cat-10K

极简的 10Key Bongo Cat 桌面宠物，一个带边框、可缩放、默认置顶的小窗口，
用户按键盘时窗口里的小猫同步做动作。双击即用，不需要安装、不需要管理员权限。

![screenshot](docs/screenshot.png)

## 下载及使用

1. 从 [releases](https://github.com/19ty84/Mania-Bongo-Cat-10K/releases) 下载 Mania-Bongo-Cat-10K.zip 并解压。
2. 双击 `Mania-Bongo-Cat-10K.exe`。
3. 在小猫窗口里按 `a s d f j k l ; 空格`，小猫会同步抬手。
4. 拖窗口边缘可以缩放（保持 16:9），拖标题栏可以移动。
5. 右键菜单：
   - **置顶** —— 切换是否总在最前面（默认关闭）
   - **重新加载键位** —— 改完 `config.txt` 后点这个，不用重启
   - **退出** —— 也可以直接点窗口的关闭按钮

## 键位配置（config.txt）

![key_bindings](docs/key_bindings.png)

每行一个键，格式 `编号=按键名`，编号 1\~10。其中编号 1\~8 对应 8 个猫爪按键，9\~10 对应 2 个尾巴按键。

同一个键可以绑给多个编号（默认空格就同时绑在 9 和 10 上，所以按空格两条尾巴一起动）。`#` 后面的内容是注释。

```
1=a
2=s
3=d
4=f
5=j
6=k
7=l
8=;
9=space
10=space
```

可用的按键名（大小写不敏感，但建议小写）：

| 类型        | 写法                                                                                                                                                                               |
| ----------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 字母 / 数字 | `a` ~ `z`、`0` ~ `9`                                                                                                                                                               |
| 符号        | `;` `=` `,` `-` `.` `/` `` ` `` `[` `\` `]` `'`                                                                                                                                    |
| 功能键      | `f1` ~ `f24`                                                                                                                                                                       |
| 特殊键      | `space` `enter` `tab` `esc` `backspace` `delete` `insert` `home` `end` `pageup` `pagedown` `up` `down` `left` `right` `shift` `ctrl` `alt` `win` `capslock` `numlock` `scrolllock` |
| 小键盘      | `numpad0` ~ `numpad9`、`numpadadd` `numpadsub` `numpadmul` `numpaddiv` `numpaddec` `numpadenter`                                                                                   |
| 长写法      | `minus` `equal` `comma` `period` `slash` `semicolon` `quote` `backslash` `lbracket` `rbracket` `backquote`                                                                         |

写错键名时，程序会弹窗指出是第几行、哪个名字不认识，并保留原来的键位。

## 自定义皮肤

把 `assets` 里同名的 PNG 换成自己的图片即可，重启程序生效：

- 文件名、数量必须一致（`base.png` + 20 张叠加图）。
- 画布大小以 `base.png` 为准，其他图片会缩放到同样大小再叠加，所以建议所有图片用同一尺寸。
- 叠加图要带透明通道；每组同一时刻只显示一张。

## 从源码编译

需要 64 位 MinGW-w64 的 `g++`（PATH 里没有时会尝试 `C:\Program Files\mingw64\bin\g++.exe`）。

```bat
build.bat
```

脚本会重新编译 exe、复制素材、生成默认 `config.txt`，输出到 `dist\Mania-Bongo-Cat-10K\`。

编译命令本身只有一条：

```bat
g++ -std=c++17 -O2 -Wall -Wextra -municode -mwindows src\main.cpp ^
    -o dist\Mania-Bongo-Cat-10K\Mania-Bongo-Cat-10K.exe ^
    -static -lgdiplus -lgdi32 -luser32 -lshell32 -lole32
```

`--write-config` 参数会按内置模板重写 `config.txt` 后直接退出，构建脚本用它生成默认配置。

## 协议

[MIT](LICENSE)

`assets/` 目录下的图片与 `Mania-Bongo-Cat-10K.psd` 适用 [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/)

## 引用与致谢

Bongo Cat 的形象最初来源于 [@StrayRogue](https://x.com/StrayRogue)
在 Twitter 上发的[一条帖子](https://x.com/StrayRogue/status/992994454058381312)，以及
[@DitzyFlama](https://x.com/DitzyFlama) 对它进行的[二创](https://x.com/DitzyFlama/status/993487015499853824)。

参考了 [Mania-Cat](https://github.com/malad1211/Mania-Cat) 的形态，
但该仓库没有开源协议，所以本项目没有使用它的任何代码或素材。代码从零编写。

感谢 [DeepSeek](https://deepseek.com/) 帮我实现了这玩意。

感谢[我自己](https://github.com/19ty84)绘制了图片。如果没有我自己，这个项目不可能实现（？）
