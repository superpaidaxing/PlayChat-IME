# PlayChat 0.2.0 beta 1：源码与构建

本目录是水杉 Windows 输入法的独立分支，基线为
`897b10180b9d086a4cd4b4f08f9a5cdb61a093b4`。修改后的完整源码、测试、词库锁、
OpenCC/cpp-pinyin 子模块源码和许可证均在对应源码归档内。归档不包含个人凭据、
Git 历史、编译缓存或 PDB。原上游的自动发版工作流保存在 `upstream-workflows/`，没有启用。

## 源码归档布局

解压后保留目录层级：`integrated-ime/` 为源码，旁边的 `app/` 仅提供锁定的 Node、
模型和 WASM 输入文件，并不运行旧弹窗。`.toolchains/vcredist/` 提供应用本地 CRT，
`tiny-zh-en-20261113/` 提供 Mozilla 许可和来源清单。
`dependency-sources/` 含本次 vcpkg 依赖的原始源码压缩包、补丁及 SHA256 清单；
`.toolchains/vcpkg/` 保存对应的端口与构建脚本，版本为
`af2c387aa62cf2d0909cd50f4049f2bee1ab682b`。

## Windows 原生构建入口

需要 Windows 10/11 x64、Visual Studio 2022 C++ 桌面开发与 Windows SDK、CMake >=3.30、
Python 3、vcpkg、Inno Setup 7.1.1。编译与安装是不同操作；构建不注册输入法。

在源码根目录执行 `python scripts/apply_version.py`。TSF 按上游方式分别配置 x64 和
Win32，使用静态 CRT：

```powershell
cmake -S windows -B windows/build64 -A x64 -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows-static
cmake --build windows/build64 --config Release --parallel 2
ctest --test-dir windows/build64 -C Release --output-on-failure
cmake -S windows -B windows/build32 -A Win32 -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x86-windows-static
cmake --build windows/build32 --config Release --parallel 2
```

Server 可在 x64 Native Tools 命令行使用 Ninja。下面的独立 manifest 包括 Boost，
免去上游单独准备 Boost 的步骤；`PLAYCHAT_BUILD_HANDWRITING=OFF` 排除非核心手写面板。

```powershell
cmake -S server -B playchat/build-server-win -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows-static-md -DVCPKG_MANIFEST_DIR="$PWD/playchat/deps" -DVCPKG_OVERLAY_PORTS="$PWD/playchat/ports" -DPLAYCHAT_BUILD_HANDWRITING=OFF -DBUILD_TESTING=ON
cmake --build playchat/build-server-win --parallel 2
```

词库按 `product-lock.json` 下载并校验：`python playchat/prepare_data.py`。
测试务必把 `PLAYCHAT_IME_DATA_DIR` 和 `PLAYCHAT_IME_CONFIG_DIR` 指到隔离的数据目录，
不要读取已安装用户的配置。完整 Server 测试入口为 `ctest --test-dir playchat/build-server-win --output-on-failure`。
Linux 可独立运行 portable suite：

```sh
cmake -S server/tests/portable -B playchat/build-policy -G Ninja
cmake --build playchat/build-policy --parallel 2
ctest --test-dir playchat/build-policy --output-on-failure
```

将两个 DLL 分别复制到 `playchat/build-tip/MetasequoiaImeTsf.dll` 和
`playchat/build-tip-x86/MetasequoiaImeTsf.dll`，然后执行
`python playchat/package.py`、`ISCC playchat/installer.iss`。打包脚本会复核模型和词库 SHA256，
复制 Server 的输出并重命名为 PlayChat，生成逐文件清单。安装包名带测试版版本号。

## 本次 Linux 交叉构建的实际工具

发布测试产物使用 Debian 13、CMake 3.31、Clang/LLD/LLVM 19、xwin 0.10.0，
MSVC CRT 14.44.17.14 与 Windows SDK 10.0.26100。xwin sysroot 和编译器属于系统工具，
不随源码归档复制。把其放在 `.toolchains/sysroot`，令 `.toolchains/clang-cl` 指向 clang-19。
TSF 使用归档中 `.toolchains/headers` 的 fmt/utfcpp；`cmake/fmt` 为头文件模式的 CMake 桥。

先运行 `python playchat/generate_overlay.py`，然后 TSF 使用
`-DCMAKE_TOOLCHAIN_FILE=../playchat/toolchain-clangcl.cmake`（x86 换成
`toolchain-clangcl-x86.cmake`），`-Dfmt_DIR=<绝对路径>/.toolchains/cmake/fmt`，
`-DBUILD_TESTING=OFF -DCMAKE_BUILD_TYPE=Release`。交叉 Server 的 toolchain 是
vcpkg 的 `scripts/buildsystems/vcpkg.cmake`，另外显式传入
`-DVCPKG_CHAINLOAD_TOOLCHAIN_FILE=<源码>/playchat/toolchain-clangcl.cmake`、
`-DVCPKG_OVERLAY_TRIPLETS=<源码>/playchat/triplets`、`-DVCPKG_TARGET_TRIPLET=x64-playchat`，
以及上面的 manifest/overlay ports 参数。必须保留这个 chainload，否则会误生成 Linux 程序。
交叉构建不能执行 Windows 的 OpenCC 字典生成器；先在原生 Linux 构建
`vendor/opencc` 的 `Dictionaries`，把生成的 `data/*.ocd2` 放到交叉树 `opencc/data/` 后再构建 Server。

实际测试日志和未验证范围见测试报告。Wine 的结果不等同真实 Windows TSF 宿主或 Dota 2 验收。

本次 Wine 10 的 `RegisterProfile` 明确返回 `E_NOTIMPL`。标准安装器对此失败会回滚，
不能在 Wine 中验证系统输入法注册。`playchat/tests/install_probe.py --wine-payload-only`
只在隔离环境里确认这两个已知对话框后核验安装载荷、模型链路及卸载；产品安装器保持严格行为。
真实 Windows 请用普通安装流程，不运行这些 Wine 专用测试助手。
