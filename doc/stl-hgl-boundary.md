---
title: "编码规范与 STL 豁免清单"
linkTitle: "编码规范"
weight: 150
date: 2026-08-15
description: "CMAudio 的 STL → HGL 使用边界、替代 API 对照表、第三方与生成代码豁免清单"
draft: false
---

# 编码规范与 STL 豁免清单

ULRE 引擎要求所有自研代码使用 CMCore 提供的 HGL 自有基础库，禁止引入 STL 容器、
字符串、IO、线程、原子等类型。本文档定义 CMAudio 内**什么算违规、什么不算违规**，
并给出经核实的 API 对照表，作为代码审查与后续开发的判定标准。

> 全项目唯一的作用域例外是 `src/Tools/TexConv`（纹理转换工具链，需脱离引擎独立发布）。
> **CMAudio 不在例外范围内**，本库受同等约束。

## 一、必须修改（硬性违规）

1. **被禁止的头文件**（出现在 `inc/` `src/` `examples/` `AudioBankTool/` 即为违规）：

   ```text
   <string> <string_view> <vector> <list> <map> <unordered_map> <set> <unordered_set>
   <queue> <stack> <thread> <mutex> <shared_mutex> <atomic> <condition_variable>
   <semaphore> <chrono> <fstream> <sstream> <iostream> <memory> <functional> <tuple> <array>
   ```

2. **上述类型的所有 `std::` 用法**：`std::string`、`std::vector`、`std::map`、
   `std::shared_ptr`、`std::atomic`、`std::function`、`std::tuple` 等。

3. **任何形式的控制台/流输出**：`std::cout`、`std::cerr`、`std::endl`、`printf`、
   `fprintf`、`puts`。日志一律走 `<hgl/log/Log.h>` 的宏。
   这是 CMAudio 中数量最大的一类违规（约 750 处，集中在 `examples/`）。

4. **手动内存管理**：裸 `new` / `delete` 管理对象生命周期，应改用 HGL 智能指针或池
   （`hgl::SharedPtr` / `hgl::AutoDelete` / `FixedValuePool` / `BlockPool` 等）。

5. **手写哈希**：自行实现 FNV1a 或其它哈希，必须用 `hgl::hash::FNV1aInit` /
   `FNV1aAppendBytes` / `FNV1aHasher64`。
   正例：`src/AudioEvent.cpp` 的 `CueNameHash` 已正确复用 `hgl::hash::FNV1a`。

## 二、保留（不算违规，理由如下）

以下用法在审查中**不应**被报告为缺陷，也不要为了"看起来干净"而替换成劣等的自研实现：

| 保留项 | 出现位置 | 理由 |
|---|---|---|
| `<cmath>` 数值函数：`std::sin/cos/sqrt/pow/exp/log/fabs/ceil/floor/asin/acos/atan` | `src/`、`inc/`、`examples/`、`lebedev/` | 纯数学内联，HGL 未提供等价 facade；`lebedev` 生成表中 1255 处 `std::sqrt` 属编译期常量求值 |
| `<algorithm>` / 手工等价：`std::min/max/clamp/fill/copy/swap/sort` | `src/`、`examples/` | 无状态算法，非容器与生命周期管理；不引入 STL 容器依赖 |
| `<cstring>` CRT：`std::memcpy/memset/strlen/strcmp/strncmp/strcpy_s` | `src/`、`examples/` | 内存与 C 字符串操作，HGL 不封装；示例里用于 `STARTUPINFO` 之类的 POD 清零与 Win32 命令行缓冲 |
| `<cstdlib>` CRT 分配：`malloc/realloc/free`（`WavReader.h`、WAV 载荷） | `examples/` | 与引擎 `hgl::MemoryPool` 无关的示例级临时缓冲；**必须与自身的 `free()` 配对**，禁止与 `delete[]` 混用 |
| `<cstdio>` 的 `fflush` | `examples/` | 仅用于刷新日志后端，非输出通道本身 |
| `<limits>` `std::numeric_limits` | `src/` | 编译期常量 traits |
| `<random>`：`std::mt19937`、`std::uniform_real_distribution`、`std::random_device` | `inc/hgl/audio/AudioMixerScene.h`、`src/AudioMixer.cpp`、`src/SoundEvent.cpp`、`src/VoiceCall.cpp`（历史遗留） | **HGL 无随机数封装**，CMCore 自身 `type/SeriesPool.h` 亦 `#include<random>`。`examples/` 已改为 `examples/DemoRandom.h`（`DemoRandom` / `DemoUniform`，保留 `dist(rng)` 写法），新增示例不要再引入 `<random>` |
| `std::memory_order_*` 枚举值 | `AudioEngineThread` | 由 `<hgl/sync/Atomic.h>` 透出的枚举，非独立 STL 依赖；原子对象本身已用 `hgl::atom<T>` |
| `<cstdint>` 定宽整型别名：`uint8_t/int16_t/uint32_t/int64_t` … | `src/`、`inc/hgl/audio/AudioClient.h`、`examples/` | **不在本次迁移范围**：`<cstdint>` 未被工程规范列入禁用头，且这些别名已固化在既有公共 API 与纯 C 导出面上（改动即破坏 ABI）。引擎**新写**代码优先用 HGL 自有的 `uint8/uint16/uint32/uint64`；`std::uint32_t`（带 `std::` 前缀）仍算违规 |
| `src/libsamplerate/`、`src/pffft/` | 上游 C 库 | 纯 C（`std::` 违规 0 处），vendored 上游，不改动 |
| `src/Ambisonics/lebedev/` 中的 `std::sqrt` 表达式 | 生成表 | 脚本生成的球面积分常量表达式，仅类型层面已迁 HGL（见下） |

若将来 HGL 为上述某类提供正式封装，应另立迁移项，不在本清单内悄悄替换。

## 三、STL → HGL API 对照（已按 CMCore 实际头文件核对）

⚠️ **注意：通用规范表中列出的 `<hgl/type/Map.h>`、`<hgl/type/List.h>`、
`<hgl/type/SortedSet.h>` 在 CMCore 中并不存在。** 以下为 CMAudio 可用的真实清单，
全部位于 `namespace hgl`：

| 现状（STL） | 目标（HGL） | 头文件 | 备注 |
|---|---|---|---|
| `std::vector<T>`（值语义 / scratch buffer） | `hgl::ValueArray<T>` | `<hgl/type/ValueArray.h>` | 亦有 `hgl::ValueArray<T[N]>` 定长特化 |
| `std::vector<T*>`（托管生命周期） | `hgl::ManagedArray<T>` | `<hgl/type/ManagedArray.h>` | 或 `hgl::PtrArray<T>`（`PtrArray.h`） |
| `std::array<T,N>`（常量表） | 原生 `constexpr T[N]` | — | 无堆分配，无需容器 |
| `std::string`（UTF-8 内容） | `UTF8String` / `U8String` | `<hgl/type/String.h>` | `AnsiString = String<char>` 等均为 typedef |
| 跨平台文件路径 | `OSString` / `OS_TEXT()` | `<hgl/type/String.h>` | |
| `std::wstring` | `WideString` | `<hgl/type/String.h>` | |
| `std::string_view` | `AnsiStringView` | `<hgl/type/StringView.h>` | |
| `std::unordered_map` | `hgl::UnorderedMap<K,V>` | `<hgl/type/UnorderedMap.h>` | 底层 ankerl unordered_dense |
| `std::map` | `hgl::OrderedMap<K,V>` | `<hgl/type/OrderedMap.h>` | 另有 `FlatOrderedMap`、`ValueKVMap` |
| `std::unordered_set` | `hgl::UnorderedSet<T>` | `<hgl/type/UnorderedSet.h>` | |
| `std::set` | `hgl::OrderedSet<T>` | `<hgl/type/OrderedSet.h>` | 底层 absl btree |
| `std::queue` / `std::stack` | `hgl::Queue<T>` / `hgl::Stack<T>` | `<hgl/type/Queue.h>` / `Stack.h` | |
| `std::ifstream` + `getline` | `hgl::io::OpenFileInputStream` | `<hgl/io/FileInputStream.h>` | RAII 类，整读后自行切分 |
| `std::ofstream` | `hgl::io::CreateFileOutputStream` | `<hgl/io/FileOutputStream.h>` | |
| `std::stringstream` | `hgl::io::MemoryOutputStream` | `<hgl/io/MemoryOutputStream.h>` | |
| `std::filesystem::*` | `hgl::filesystem::Path` / `FileExist` / `MakePath` / `DeleteTree` | `<hgl/filesystem/Path.h>`、`FileSystem.h` | |
| `std::shared_ptr` / `weak_ptr` / `unique_ptr` | `hgl::SharedPtr` / `hgl::WeakPtr` / `hgl::AutoDelete` | `<hgl/type/Smart.h>` | |
| `std::atomic<T>` | `hgl::atom<T>` | `<hgl/sync/Atomic.h>` | |
| `std::mutex` / `lock_guard` | `hgl::Mutex` / `hgl::MutexLock` | `<hgl/sync/Mutex.h>` | |
| `std::shared_mutex` | `hgl::RWLock` + `ReadLockGuard` / `WriteLockGuard` | `<hgl/sync/RWLock.h>` | |
| `std::thread` | `hgl::Thread` | `<hgl/thread/Thread.h>` | |
| `std::chrono::*` | `hgl::GetTimeSec()` / `GetUptimeSec()` / `hgl::Timestamp` | `<hgl/time/Time.h>`、`Timestamp.h` | |
| 手写 FNV1a | `hgl::hash::FNV1aInit` / `AppendBytes` / `FNV1aHasher64` | `<hgl/util/hash/FNV1a.h>` | |
| `std::cout/cerr/endl`、`printf/fprintf` | 见下节日志宏 | `<hgl/log/Log.h>` | |

### `hgl::ValueArray` 常用 API

```cpp
hgl::ValueArray<float> buf;
buf.Resize(256);              // 设定元素数量（会构造）
buf.Reserve(512);             // 预留容量
buf.Add(1.0f);                // 尾部追加
buf.GetCount();               // 元素数（返回 int）
float *p = buf.GetData();     // 裸指针，可直接喂给 DSP 例程
buf[0] = 1.0f;                // 下标访问；越界检查用 At()/Get()
buf.Clear();
```

选型建议：固定长度的 DSP scratch buffer 优先用原生数组或 `ValueArray<T[N]>` 特化，
避免为一次性栈上/池上缓冲引入堆分配。

### 已核对的容器与字符串陷阱（迁移中实测）

| 现象 | 诊断 | 正确写法 |
|---|---|---|
| `ValueArray<float> v(N);` 报 C2665 | `ValueArray` **没有** `(count)` / `(count, value)` 构造函数，只有默认、`(const T*, int)`、拷贝、`initializer_list` | `ValueArray<float> v; v.Resize(N);`（零初始化，等价 `std::vector<float>(N)`）；需填充值时再 `Fill()`/循环赋值 |
| `ValueArray<int16_t> a == b` 报 C2678 | `operator==` 只存在于非平凡可拷贝类型的特化中，POD 元素版本没有比较运算符 | 逐元素比较（示例层用 `hgl::audio::DemoArrayEqual(a, b)`） |
| `ManagedArray<T>` 里再 `Add(ptr)` 造成重复入容器 | `T *Create(ARGS&&...)` **已经**把新对象追加进数组 | `Create()` 之后不要再 `Add()` |
| 含 `AnsiString` 成员的结构体放 `ManagedArray` 编译失败 | 该容器要求 `!is_trivially_copyable_v<T>`，但访问一律走指针语义 | 元素用 `->` 访问；纯值语义请用 `ValueArray<Struct>` |
| 裸 `new`/`delete` 被规则禁止但需要 RAII | — | 单所有者用 `hgl::AutoDelete<T>`，共享用 `hgl::SharedPtr<T>`（`<hgl/type/Smart.h>`），数组缓冲用 `ValueArray` |
| `AnsiString::hexOf(...)` 报 C2665 | **CMCore 潜在缺陷**：`Str.Number.h` 内 `hexOf` 调用的 5 参数 `hgl::htos(tmp,size,value,num,upper)` 重载并不存在 | 不要实例化 `hexOf`；直接 `hgl::htos_lower<char, T>(buf, size, v)`（见 `examples/DemoConsole.h::DemoHex`） |
| `if (x) GLogError(...); else ...` 报 C2181 | `GLogXxx`/`LogXxx` 宏展开为 `{ ... }` 语句块，`if` 的单语句体被吞掉 | 日志宏所在分支一律写复合语句 `{ }` |

Qt 侧（`AudioBankTool/`）把 `QString` 转 `OSString` 时不要用 `toStdWString()`，改走
`toWCharArray()` + `String(const T*, int)`（实现见 `AudioBankTool/src/MainWindow.cpp` 的
`QtToOSString()`），这样既避开 `std::wstring`，也避开一次多余的长度扫描。

## 四、日志规范

CMAudio 已有 8 个类使用 `OBJECT_LOGGER`、约 116 处 HGL 日志调用。新增或改造输出时，
按下表选择模式（详见 `.ai/skills/SKILL_LOGGING_REFERENCE.md`）：

| 场景 | 模式 | 写法 |
|---|---|---|
| 类成员方法 | 模式 1 | 类内声明 `OBJECT_LOGGER`，方法里 `LogInfo(...)` |
| 全局/工具函数（少量） | 模式 2 | 直接 `GLogInfo(...)` |
| 一个模块多个类共享前缀 | 模式 3 | `DEFINE_LOGGER_MODULE(Audio)` + `EXTERN_LOGGER_MODULE(Audio)` + `MLogInfo(Audio, ...)` |
| 单文件自由函数 / example 程序 | 模式 4 | `DEFINE_LOGGER_MODULE(AudioDemo)` + `USE_MODULE_LOGGER(AudioDemo)` + `FLogInfo(...)` |

`examples/` 的既有输出是 `std::cout << ... << std::endl` 流式写法（约 340 余处），
逐点改写成 `FLogXxx` 会改变测试输出的排版。因此统一走 **`examples/DemoConsole.h` 薄封装**：
`hgl::audio::DemoOut()` / `DemoErr()` 返回一个语句累积器，析构时把整行交给
`GLogInfo` / `GLogError`（模式 2）；`DemoEndl` 等价于换行；`DemoHex(v)` 取代 `std::hex`。
新增的裸 `printf` 类输出直接写 `GLogXxx`。差异说明：

- 文本按**整行**进入日志后端，前缀（时间、模块、级别）由 HGL logger 决定，不再是对齐的裸控制台列。
- 浮点用 `AnsiString::floatOf(v, 6)`（固定 6 位小数），与 ostream 默认的 6 位有效数字不同。
- 循环内的输出仍受下一节限制，不得逐样本打印。

实时路径限制：**禁止在逐帧或逐块 DSP 循环内输出日志**。原有的循环内 `std::cout`
应改为循环结束后聚合输出一次，或直接删除。

## 五、示例层的缓冲所有权契约

1. `AudioMixerScene::GenerateScene(void** out, uint* size, float duration)` 返回的缓冲由
   引擎侧内存池（`pool_buffer.Ensure()/Get()`）持有，**调用方不得 `delete[]`/`free()`**，
   函数结束即失效。历史上 `scene_city_test.cpp` / `scene_swarm_test.cpp` 自行
   `delete[] (char*)outputData`，造成 double-free 并使进程以非 0 退出。
2. `WavReader::Load()` 的输出用 `malloc` 分配，示例必须用 `free()` 释放，二者配对，
   不要与上面第 1 条的池缓冲混淆。
3. `GenerateScene` 还硬性要求 `output.sample_rate` 与每个 source 的 `sample_rate`
   相等、声道数一致；示例配置（`configs/*.toml`）与 `wav_samples/` 素材必须匹配，
   素材由使用者自备。

## 六、不可破坏的跨边界约束

以下三处是 ABI 边界，改造容器类型时**一律不得改动**：

1. `src/AudioDecode.h` —— 解码/编解码/MIDI 插件的四套函数指针接口，
   `AudioCodecPlugInInterface` 的 `ver = 5`。字段类型与顺序决定了已发布插件 DLL 的兼容性。
2. `AudioEvent` 必须保持 48 字节定长 POD（源码内有 `static_assert` 锁布局），
   `AudioEventResult` 保持 16 字节。事件要跨命名管道传输，不能内嵌堆容器。
3. `CMP.AudioClient` 的纯 C 导出面，不得出现任何 C++ 类型。

4. `AudioBankTool/`（`src/MainWindow.cpp`、`src/main.cpp`、`verify/bank_e2e_verify.cpp`）**没有被
   任何 CMake target 引用**，改动只能靠静态审查，不会在 `cmake --build` 中暴露编译错误；
   若要把它们纳入构建，必须单独新建 target，不能指望现有 `BUILD_EXAMPLES` 开关。
   其中 `verify/bank_e2e_verify.cpp` 已改为 HGL 日志 + `hgl::io` 文件流 + `ValueArray`，
   不再使用 `FILE*`、`new uint8_t[]` 与 `std::printf`。

## 七、回归自查命令

`CMAudio/` 未纳入主仓库 git 索引，`git grep` 覆盖不到，用 PowerShell 自查：

```powershell
Set-Location E:\ULRE\CMAudio

# 1) 被禁止的头文件（应无输出）
#    注意：C 头 <string.h> 不会命中（模式要求 string 后紧跟 '>'），只有 C++ 的 <string> 才算违规。
#    <random> 按第二节属"保留"项，故不列入此模式；要单独盘点时把它加回去即可。
Get-ChildItem inc,src,examples,AudioBankTool -Include *.h,*.hpp,*.inl,*.cpp -Recurse |
  Where-Object { $_.FullName -notmatch 'libsamplerate|pffft|Plug-Ins' } |
  Select-String -Pattern '#include\s*<(string|string_view|vector|list|map|unordered_map|set|unordered_set|queue|stack|memory|functional|tuple|array|thread|mutex|shared_mutex|atomic|condition_variable|semaphore|chrono|fstream|sstream|iostream)>'

# 2) 控制台/流输出（应无输出；fflush 不算）
#    豁免：上游 C 库 libsamplerate/pffft、非构建范围内的 Plug-Ins、
#    以及 examples/DemoConsole.h（其命中全在注释里，实际输出走 HGL 日志宏）。
Get-ChildItem inc,src,examples,AudioBankTool -Include *.h,*.hpp,*.inl,*.cpp -Recurse |
  Where-Object { $_.FullName -notmatch 'libsamplerate|pffft|Plug-Ins|DemoConsole\.h' } |
  Select-String -Pattern 'std::(cout|cerr|endl|hex|dec)|std::printf|std::fprintf|(?<![A-Za-z_])(printf|fprintf)\s*\('

# 3) 保留项盘点（有输出属正常，用于确认没有被扩大）
Get-ChildItem inc,src,examples,AudioBankTool -Include *.h,*.hpp,*.inl,*.cpp -Recurse |
  Where-Object { $_.FullName -notmatch 'libsamplerate|pffft|Plug-Ins' } |
  Select-String -Pattern '#include\s*<(random|cmath|cstring|cstdint|cstdio|algorithm)>'

# 4) ABI 哨兵（应保持原值）
Get-ChildItem src,inc -Include *.h,*.cpp -Recurse |
  Select-String -Pattern 'ver = 5|sizeof\(AudioEvent\)|sizeof\(AudioEventResult\)'
```

> 用后缀匹配（如把 `string.h` 也当成 `string`）的第三方扫描脚本会把 C 头 `<string.h>`
> 和注释里的 `std::cout`/`printf` 字样一并报出来，属已知误报；核对时以上面 1)、2) 两条为准。
