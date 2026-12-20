# Open DripLite v3.3--DogShit Client

因为这个傻逼客户端的 dev 封禁了我的账户，并且 DMCA 下架了我的仓库，所以我还原了这个端。全程使用溜溜梅还原，bug 很多，但我不想在这一坨狗屎上花费更多时间。

致谢：x3z 提供 DripLite crack。  
致谢：OpenCode、Codex。

## 简介

这是一个 Windows x64 原生 C++ 客户端还原项目，构建 DLL 与注入器，供 Minecraft 运行后加载。源码当前包含面向 Minecraft 1.8.9 和 1.21.4 的实现。还原尚不完整，功能和兼容性可能存在问题。

游戏内截图：

![Drip Lite DOGSHIT Client Cracked 游戏画面](assets/readme/gameplay.png)

![Deobf?](assets/readme/deobf.png)

## 构建

需要 Windows x64、MinGW-w64、Ninja、CMake、x64 JDK 17 和 Python 3。设置 `JAVA_HOME` 指向 JDK 后，在源码目录运行：

```powershell
cmake --fresh --preset windows-x64-release
cmake --build --preset windows-x64-release --parallel
python -B tools/package_delivery.py
```

打包结果位于 `out/release/driplite-win-x64/`，包含注入器和客户端 DLL。将两份文件放在同一目录，Minecraft 已运行时启动 `opendrip_injector.exe`。

## 许可证

本项目按 GNU GPLv3-only 发布，完整文本见 [LICENSE](LICENSE)。该声明仅适用于发布者有权许可的内容，不改变第三方或上游代码、素材各自的授权与权利状态。
