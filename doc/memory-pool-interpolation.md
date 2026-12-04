---
title: "内存池与插值"
linkTitle: "内存池与插值"
weight: 35
date: 2026-08-15
description: "AudioMemoryPool 内存池、缓冲所有权约定与 InterpolationType / LinearResampler 插值工具"
draft: false
---

# 内存池与插值

## 概述

混音、重采样、场景生成是每帧执行的热路径，缓冲尺寸随轨道数/时长变化。若每次都向系统堆申请/归还内存，会带来分配器锁竞争、碎片与不确定的延迟抖动。CMAudio 的做法是：**对象自带内存池，容量只增不减，缓冲整体重写复用**。

- `AudioMemoryPool<T>`：header-only 模板（`inc/hgl/audio/AudioMemoryPool.h`，无对应 .cpp），被 `AudioMixer`（`AudioMemoryPool<float>`）与 `AudioMixerScene`（`AudioMemoryPool<char>`）持有。
- `AudioBuffer` 的 PCM 最终上传为 OpenAL 缓冲对象，解码临时数据上传后立即归还；资源级复用由 `AudioAssetManager` 的缓存去重 + 引用计数完成。
- 插值工具分两层：`InterpolationType` / `Interpolation`（标量插值，header-only）与 `LinearResampler`（流式重采样）；高质量离线重采样走 libsamplerate（`AudioResampler.h`）。

## AudioMemoryPool

真实接口（抄录自头文件）：

```cpp
template<typename T>
class AudioMemoryPool
{
public:
    AudioMemoryPool(const OSString& name = OS_TEXT("Pool"));
    ~AudioMemoryPool();                                   // 自动 Release()
    void Ensure(uint requiredSize);                       // 确保容量（元素数量）
    T* Get();
    const T* Get() const;
    uint GetSize() const;                                 // 当前容量（元素数量）
    void Clear();                                         // memset 清零，不释放
    void Release();                                       // 释放并归零
};
```

要点：

- **增长策略**：`Ensure` 不足时按 1.5 倍扩容（`bufferSize + (bufferSize >> 1)`），且至少满足 `requiredSize`；扩容**不保留旧数据**——混音缓冲是"先清零再填充"的整体重写语义，省去无意义拷贝。
- **单位是元素数量**：`AudioMemoryPool<char>` 传字节数，`AudioMemoryPool<float>` 传采样数；`GetSize()` 是容量，可能大于本次实际使用量。
- **线程安全**：无任何内部锁，非线程安全。池作为成员被宿主对象独占（一个 mixer/scene 一套），应在单线程热路径内使用。
- **统计**：没有命中率/分配次数计数器；可观测信息只有 `GetSize()` 与扩容时的 `GLogInfo` 日志（带构造时传入的池名，如 `AudioMixer::pool_buffer`）。
- 禁止拷贝构造/赋值；生命周期随宿主对象，析构自动回收。

## 缓冲与所有权矩阵

| 路径 | 谁分配 | 谁释放 | 何时失效 |
|---|---|---|---|
| `AudioAssetManager::Acquire` 返回的 `AudioBuffer*` | 管理器（缓存未命中时加载并登记） | 引用计数归零时管理器自动卸载；`Clear()` 无视计数强制清空 | 最后一次 `Release` 或 `Clear()` 之后 |
| `AudioMixer::Mix` 输出 | 引擎内部（`ConvertFromFloat`） | **调用方**，须 `delete[]`（头文件注明"需要调用者释放"） | 调用方释放后 |
| `AudioMixerScene::GenerateScene` 输出 | 场景内存池（`pool_buffer` / `temp_buffer`） | **禁止释放**，池随场景析构自动回收 | 下一次 `GenerateScene`（扩容或清零覆写）或场景析构 |
| `Resample` / `ResampleMono` 输出 | 引擎内部 | **调用方**，须 `delete[]`（`AudioResampler.h` 注明） | 调用方释放后 |

`GenerateScene` 的所有权依据（以实现为准）：

- `src/AudioMixerScene.cpp:336` 函数定义；`381–383` 行 `pool_buffer.Ensure(totalSize)` 后直接取 `pool_buffer.Get()` 作为输出缓冲；`559–560` 行非浮点路径 `*outputData = outputBuffer`。
- 浮点混音路径经 `ConvertFloatToOutput`（`src/AudioMixerScene.cpp:202–266`）写入 `temp_buffer`，同样是池内存。
- 示例注释佐证：`examples/scene_city_test.cpp:154`、`examples/scene_swarm_test.cpp:111`——"outputData 由 AudioMixerScene 内存池持有，禁止释放"。
- ⚠️ `AudioMixerScene.h` 中 `GenerateScene` 的注释"需要调用者释放"是历史遗留，与实现不符；`AudioMixer::Mix` 的同名注释则是正确的（其输出确为调用方所有）。

`AudioBuffer` 与池的关系：`AudioBuffer` 本身不持有 `AudioMemoryPool`——`Load/SetData` 把解码数据上传为 OpenAL buffer（`alBufferData`），解码临时数据随即释放；`SetData` 的 EQ 路径用 `ValueArray<char>` 做一次性拷贝（`Resize` 后 `memcpy`）。池化发生在混音层，资源层靠缓存去重。`AudioAssetManager` 的缓存操作由内部 `Mutex` 保护；后台解码线程只做 IO+解码，OpenAL 上传固定在主线程 `Update()`。

## 生命周期常见错误

**1. 跨调用持有池缓冲（悬垂指针）**

```cpp
void *a=nullptr, *b=nullptr; uint sa=0, sb=0;
scene.GenerateScene(&a,&sa,2.0f);
scene.GenerateScene(&b,&sb,3.0f);
// 错误：此后继续读 a —— 第二次调用可能已扩容（旧块被回收）或清零覆写
```

正确写法：需要保留结果时立即拷贝到自有数组：

```cpp
hgl::ValueArray<char> keep;
keep.Resize((int)sa);                    // 零初始化后再填充
memcpy(keep.GetData(), a, sa);           // 此后只读 keep
```

**2. 释放池托管缓冲（重复释放）**

对 `GenerateScene` 的输出执行任何释放操作（数组释放、`free`、交给智能指针托管）都是错误：池仍持有该内存，下次 `Ensure` 扩容或场景析构时会再次回收同一块，构成重复释放。正确做法是**只使用、不释放**，让池随宿主析构。对比：`AudioMixer::Mix` 与 `Resample` 的输出必须释放（见上表），两者契约相反，不可混淆。

**3. 引用计数配对错误**

```cpp
AudioBuffer *buf = assets.Acquire(OS_TEXT("horn.wav"));   // 计数 +1
// ... 使用 ...
assets.Release(buf);                                     // 计数 -1，归零时自动卸载
```

- 错误：把 `Acquire` 得到的指针交给 `AutoDelete`/智能指针托管，或绕过管理器直接销毁——归零路径会再次回收，且缓存里留下悬垂条目。
- 错误：`Acquire` 两次只 `Release` 一次（泄漏），或对同一指针 `Release` 两次（计数下溢；`Release` 对计数为 0 的缓冲直接忽略，但配对逻辑已错）。
- `Clear()` 无视引用计数强制清空，调用后所有已借出指针立即失效。
- 异步预加载（`AcquireAsync` + `Update`）登记的缓冲计数为 0，此时 `Release` 会被忽略；须先 `Acquire` 命中缓存再配对释放。

**4. 越界读写**

- `Ensure(n)` 的 n 是元素数：对 `AudioMemoryPool<float>` 误传字节数会申请 4 倍容量（浪费）；对 `AudioMemoryPool<char>` 误传采样数则容量不足（越界）。
- 有效数据范围以本次输出的 `outputSize` 为准，不是 `GetSize()*sizeof(T)`；容量尾部是未初始化的旧内存。
- `Ensure` 扩容不保留旧数据：不要把池当累积缓冲用；`Clear()` 只清零、不缩小容量。

## 插值工具

### InterpolationType 与 Interpolation

真实枚举（`inc/hgl/audio/InterpolationType.h`，header-only）：

```cpp
enum class InterpolationType
{
    Linear,         // 线性插值 - 最快，但可能产生突变
    Cosine,         // 余弦插值 - 平滑过渡，适合音频
    Cubic,          // 三次插值 - 更平滑，需要4个点
    Hermite,        // Hermite插值 - 最平滑，考虑切线
    EqualPower,     // 等功率插值 - 用于音频交叉淡化，保持总能量恒定
    Exponential,    // 指数插值 - 模拟人耳感知的音量变化（dB刻度）
    SCurve          // S曲线插值 - 平滑的ease-in/ease-out，类似smoothstep
};
```

`Interpolation` 全静态工具类，关键签名：

```cpp
static inline float Linear(float v0, float v1, float t);
static inline float Cosine(float v0, float v1, float t);
static inline float Cubic(float v0, float v1, float v2, float v3, float t);
static inline float Hermite(float v0, float v1, float v2, float v3, float t,
                            float tension = 0.0f, float bias = 0.0f);
static inline float EqualPower(float v0, float v1, float t);
static inline void  CrossfadeGain(float t, float &gain_a, float &gain_b);
static inline float Exponential(float v0, float v1, float t);
static inline float SCurve(float v0, float v1, float t);
static inline float Interpolate(InterpolationType type, float v0, float v1, float t);
static inline float Interpolate(InterpolationType type, float v0, float v1, float v2, float v3, float t);
```

公式速览（t ∈ [0,1]）：

- 线性：`v0 + (v1-v0)·t`；余弦：把 t 换成 `(1-cos(πt))/2` 再做线性。
- 三次：4 点多项式 `a0·t³ + a1·t² + a2·t + a3`，其中 `a0=v3-v2-v0+v1`、`a1=v0-v1-a0`、`a2=v2-v0`、`a3=v1`。
- Hermite：以 tension/bias 修正相邻差分得到切线 m0/m1，按 `(2t³-3t²+1)·v1 + (t³-2t²+t)·m0 + (t³-t²)·m1 + (-2t³+3t²)·v2` 求值。
- 等功率：θ=t·π/2。单点过渡 `v0·cosθ + v1·sinθ`（中点 ≈0.707 即 -3dB）；双信号 crossfade 用 `CrossfadeGain` 取 `gain_a=cosθ, gain_b=sinθ`，满足 `gain_a²+gain_b²=1`，输出 `A·gain_a + B·gain_b` 总功率恒定。
- 指数：对数空间线性 `exp(log v0 + t·(log v1 - log v0))`，v0/v1 下限钳到 1e-6，贴合人耳 dB 感知，适合音量渐变。
- S 曲线：smoothstep `3t²-2t³`，端点导数为 0。
- 2 点版 `Interpolate` 遇到 `Cubic/Hermite` 自动回退线性（缺邻点）；4 点版才走完整算法。

### LinearResampler（流式线性重采样）

```cpp
void Init(float sample_rate,float ratio=1.0f);   // ratio=输出/输入 样本数比
void SetRatio(float r);                          // 与 Init 同样钳制到 [0.5, 2.0]
float GetRatio()const;
void Reset();
void Process(const float *in,int count);         // 追加输入
int  GetOutputCount()const;
int  ReadOutput(float *out,int max_count);       // 取走输出（FIFO）
```

实现要点（`src/LinearResampler.cpp`）：

- `ratio` 钳制在 **[0.5, 2.0]**；`sample_rate` 仅记录，重采样比率独立。
- 以 `double pos` 累积相位、`step=1/ratio` 推进，在 [上一输入样本, 当前输入样本] 区间内线性插值产出；首个输入样本直通。跨 `Process` 调用保留 `last_in/pos`，天然流式。
- 输出暂存 `ValueArray<float>` FIFO，`ReadOutput` 拷贝后 `Delete(0,n)` 移除已读部分。
- 单声道 float 接口；多声道需按声道各建一个实例。

### 重采样比率与抗混叠

- 相同时长下 `ratio = 输出采样率/输入采样率`；`ratio<1` 降采样（时长变短、频率上移），`ratio>1` 升采样。`examples/voice_fx_test.cpp` 验证：1kHz 正弦经 `ratio=0.5` 后主频 ≈2kHz、样本数减半。
- 线性插值等价三角核重建，抗混叠能力弱：降采样会把高于新奈奎斯特频率的成分折叠回可闻带。整数比率（2×、0.5× 等）时采样相位周期重复，镜像分量落在谐波位置、听感相对不刺耳；加上语音热路径对 CPU 极敏感，故 `LinearResampler` 只做 0.5–2.0 的温和比率，大比率/高质量需求走 SINC。
- WSOLA 是"变速不变调"的时域拼接算法，与 `LinearResampler` 组合（WSOLA 变速 + 重采样补偿音高）实现"变调不变速"，细节见[语音通话链](voice-call.md)。

### 与 libsamplerate 的取舍（AudioResampler）

```cpp
enum class ResampleQuality { Linear, SincFastest, SincMedium, SincBest };

bool Resample(const void* inputData, uint inputSize, const AudioDataInfo &inputInfo,
              uint outputSampleRate, const AudioDataInfo &outputInfo,
              ResampleQuality quality, void** outputData, uint* outputSize);
bool ResampleMono(/* 同参数，向后兼容别名 */);
```

- 一次性（`src_simple`，`end_of_input=1`）处理整段数据；支持 mono/stereo/quad/5.1/6.1/7.1，8/16/32 位整型与 float32；输入输出声道数必须一致，不做声道重映射。
- `outputInfo.channels/bits_per_sample` 为 0 时继承输入格式；输出帧数 `ceil(输入帧数 × ratio)`。
- 质量映射：`Linear→SRC_LINEAR`，`SincFastest/Medium/Best→SRC_SINC_*`；SINC 带抗混叠滤波，质量高、CPU 开销大。

| 维度 | LinearResampler | AudioResampler（libsamplerate） |
|---|---|---|
| 接口 | 流式 Process/ReadOutput | 一次性整段 |
| 比率 | 0.5–2.0 | 任意（double ratio） |
| 抗混叠 | 无（线性核） | SINC 档位带滤波 |
| 开销 | 每样本 O(1)，适合实时语音 | 随质量档上升，适合离线/加载期 |
| 输出所有权 | 写入调用方提供的数组 | 调用方所有，须 `delete[]` |

`AudioMixer` 的轨道变调（`ApplyPitchShift`）内部即用 libsamplerate 高质量重采样；`AudioMixerScene` 的随机 pitch 也经此路径。

## 完整示例

```cpp
#include <hgl/audio/AudioAssetManager.h>
#include <hgl/audio/AudioMixerScene.h>
#include <hgl/audio/LinearResampler.h>
#include <hgl/type/ValueArray.h>
#include <hgl/type/String.h>
#include <hgl/log/Log.h>
#include <cstring>

using namespace hgl;
using namespace hgl::audio;

void SceneAndResampleDemo(AudioMixerScene &scene, AudioAssetManager &assets)
{
    // 1) 资源：Acquire/Release 配对，指针由管理器托管
    AudioBuffer *buf = assets.Acquire(OS_TEXT("horn.wav"));
    if(!buf){ GLogError(u8"音效加载失败"); return; }

    // 2) 场景生成：输出是池托管缓冲，只使用、不释放
    void *data=nullptr; uint size=0;
    if(scene.GenerateScene(&data,&size,3.0f))
    {
        ValueArray<char> keep;
        keep.Resize((int)size);              // ValueArray 无 (count) 构造，Resize 零初始化
        memcpy(keep.GetData(), data, size);  // 需要跨帧保留时拷贝一份
        GLogInfo(u8"场景生成 %u 字节", size);
    }

    // 3) 流式重采样：ratio=0.5 → 时长减半、频率×2
    LinearResampler rs;
    rs.Init(48000.0f, 0.5f);
    // rs.Process(pcm, count);               // 喂入单声道 float 数据
    ValueArray<float> out, tmp;
    tmp.Resize(4096);
    while(rs.GetOutputCount() > 0)
    {
        int n = rs.ReadOutput(tmp.GetData(), 4096);
        out.Add(tmp.GetData(), n);
    }

    assets.Release(buf);                     // 计数归零时管理器自动卸载
}
```

更多可运行示例：`examples/scene_city_test.cpp`、`examples/scene_swarm_test.cpp`（场景池输出）、`examples/mixer_basic_test.cpp`（Mix 输出的调用方释放）、`examples/voice_fx_test.cpp`（WSOLA→LinearResampler→PitchShifter 链）、`examples/wav_resample.cpp`（libsamplerate 档位）、`examples/asset_manager_test.cpp`、`examples/async_load_test.cpp`（缓存与异步加载）。

## 注意事项

- **`hgl::ValueArray` 没有 `(count)` / `(count, value)` 构造函数**（只有默认、`(const T*, int)`、拷贝、初始化列表）。需要定长缓冲时先 `Resize(n)`（零初始化）再填充，如 `tmp.Resize(4096)`、`AudioBuffer::SetData` EQ 路径的 `eq_data.Resize((int)size)`。
- **`ValueArray` 的 `operator==` 只存在于数组类型特化 `ValueArray<T[N]>`**；比较两个裸 POD 数组（如 `ValueArray<float>`）要逐元素循环比较，不能直接 `a == b`。
- 池非线程安全、扩容不保留旧数据、`GetSize()` 是容量而非有效数据量——三者共同决定"单线程、整体重写、按 outputSize 读取"的使用范式。
- `GenerateScene` 与 `Mix` 的输出所有权相反（池托管 vs 调用方所有），头文件注释有历史遗留错误，以本文矩阵与实现为准。
- 长音乐不要走 `AudioBuffer` 全量加载（一次性载入内存），用流式 `AudioPlayer`；`SuggestAudioLoadMode` 按文件大小（默认 1MB 阈值）给出建议。

## 相关手册

- [资源管理](asset-management.md)
- [核心引擎](core-engine.md)
- [重采样与混音](resample-mix.md)
- [语音通话链](voice-call.md)
- [STL/HGL 边界](stl-hgl-boundary.md)
