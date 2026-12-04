---
title: "卷积与 FFT"
linkTitle: "卷积与 FFT"
weight: 105
date: 2026-08-15
description: "Convolver 分区卷积混响与 AudioFFT / SplitComplex / pffft FFT 基础设施"
draft: false
---

# 卷积与 FFT（Convolver / AudioFFT）

`Convolver` 用脉冲响应（IR）对任意长度输入流做实时卷积，用于卷积混响与 HRTF 双耳化；
`AudioFFT` 包装第三方 pffft 提供实信号 FFT；`SplitComplex` 是配套的拆分复数频谱缓冲。
三者均在 `hgl::audio`，纯 CPU 实现，不依赖 OpenAL EFX。
移植自 Amplitude Audio SDK（Apache 2.0），算法源自 HiFi-LoFi FFTConvolver / AudioFFT（MIT）。

## 概述：为什么不能直卷积

时域直卷积 `y[n] = Σ_{k=0..L-1} x[n-k]·h[k]`，每样本每声道需 L 次乘加。
2 秒房间 IR @48kHz 即 L=96000，约 4.6×10⁹ 次乘加/秒/声道，实时线程不可行。
基于 FFT 的卷积把整段复杂度从 O(N·L)（N≈L 时即 O(N²)）降到 O((N+L)·log(N+L))：

```text
循环卷积定理:  x ⊛ h = IFFT( FFT(x) · FFT(h) )        (⊛ 为循环卷积)
补零到 ≥ N+L-1 后,循环卷积结果与线性卷积一致
重叠相加(OLA): 每块逆变换的后半段与下一块的前半段相加,拼出连续输出
```

## FFT 基础设施

### AudioFFT（实信号 FFT，包装 PFFFT）

```cpp
class AudioFFT
{
public:
    static uint64 GetOutputSize(uint64 input_size);   ///< 分裂复数缓冲长度 = input_size/2+1
    void Initialize(uint32 size);                     ///< size 必须为 2 的幂;0 = 释放
    void Forward(const float *input,SplitComplex &out)const;  ///< 正变换,input 长度 = size
    void Backward(float *output,SplitComplex &in)const;       ///< 逆变换,output 长度 = size,含 1/N 缩放
};
```

- 实数变换（`PFFFT_REAL`）：N 个实数样本 → N/2+1 个复数 bin（负频率由对称性省略）。
- 包装层约束 size 为 2 的幂；`Initialize(0)` 释放后端 setup，此后 Forward/Backward 为空操作。
- PFFFT 原生不缩放（`BACKWARD(FORWARD(x)) = N·x`），`Backward` 内部已乘 1/N，往返恢复原信号。
- 不可拷贝。每次变换内部用 `pffft_aligned_malloc` 申请/释放对齐临时缓冲，
  调用方的 input/output 指针**无需**对齐。

### SplitComplex（拆分复数布局）

实部/虚部分别存于两个连续的 `hgl::ValueArray<float>`（各 N/2+1 个），而非交错复数：
SIMD 可对 re/im 各自连续加载，频域乘加是紧凑循环，无解交错开销。

```text
PFFFT ordered 的 bin0 打包约定:
  re[0] = F(0)      // DC,纯实数
  im[0] = F(N/2)    // Nyquist,纯实数     —— 两者合占一个复数槽 F(0)+i·F(N/2)
  re[k] + i·im[k] = F(k),  k = 1..N/2-1
```

因此频域乘法必须对 bin0 的 re/im **分别做实数乘**，否则 DC 与 Nyquist 交叉污染——
`Convolver::ComplexMultiplyAccumulate` 对 bin0 做了特判。

```cpp
class SplitComplex
{
public:
    explicit SplitComplex(uint32 initial_size=0);
    void Release();
    void Resize(uint32 new_size,bool clear=false);   ///< 新增长的部分清零;clear=true 全部清零
    void Clear();
    void CopyFrom(const SplitComplex &other);
    uint32 GetSize()const;
    float *re();        const float *re()const;
    float *im();        const float *im()const;
};
```

不可拷贝/赋值（频谱缓冲较大，避免意外深拷贝；显式复制用 `CopyFrom`）。

### pffft 后端（第三方库，不参与 HGL 迁移）

`src/pffft/` 是 vendored 第三方 C 库：FFTPACKv4（NCAR，1985）→ Julien Pommier 的
PFFFT（2013，FFTPACK 许可）→ HiFi-LoFi AudioFFT（MIT）→ Amplitude → 本项目。
它保留原始 C 实现与许可证，**不属于 STL→HGL 迁移范围**。公共接口中本项目实际用到：

```cpp
PFFFT_Setup *pffft_new_setup(int N, pffft_transform_t transform);  // PFFFT_REAL / PFFFT_COMPLEX
void pffft_destroy_setup(PFFFT_Setup *);
void pffft_transform_ordered(PFFFT_Setup *,const float *input,float *output,
                             float *work,pffft_direction_t direction);
void *pffft_aligned_malloc(size_t nb_bytes);
void pffft_aligned_free(void *);
```

- SIMD：SSE（x86）/ NEON（ARM）/ Altivec（PowerPC），无 SIMD 时回退标量；
  `pffft_simd_arch()` / `pffft_simd_size()` 可查询编译期启用的指令集。
- 原生长度约束 N = 2^a·3^b·5^c（a≥5），最佳性能区间 128≤N≤8192；包装层只用 2 的幂。
- 所有 `float*` 须 16 字节对齐（由包装层的对齐临时缓冲解决）。
- `PFFFT_Setup` 只读、可跨线程共享；每个 `AudioFFT` 实例独占自己的 setup。
- pffft 另有无序变换 + `pffft_zconvolve_accumulate` 的原生序快速卷积路径；
  本项目为对齐 HiFi-LoFi 语义采用 ordered 布局 + 自写复数乘加。

## Convolver：均匀分区卷积

分区卷积（partitioned convolution）：把长 L 的 IR 切成 P=ceil(L/B) 段（每段 B 个样本，
补零到 2B 后 FFT 缓存）；输入按 B 分块，当前块频谱与各 IR 段频谱逐点乘加，
一次逆变换得 2B 输出，后 B 个样本存为 overlap 加到下一块（重叠相加）。

```text
直卷积:            O(N·L)  (N≈L 时 O(N²))
均匀分区卷积:      每块 2 次 FFT(2B) + P 次 ≈B 点频域乘加
                   每秒复数 MAC ≈ sr·L/B,FFT ≈ 2·sr/B 次(长度 2B)
经典均匀分区延迟:  latency ≈ block_size   (攒满一块才处理)
```

**本实现为零算法延迟**：`Process` 每次调用都对"尚未攒满"的输入块重新做正变换，
并与 IR 第 0 段直接乘加后立即输出（头文件注释"无延迟，重叠相加法"），
样本在同一次调用内进出。其余 P-1 段的历史贡献（`_preMultiplied`）仅在输入缓冲
由空变非空时预计算一次，后续调用只追加第 0 段乘积。代价：每次调用至少一对
正/逆变换，调用粒度远小于 block_size 时 CPU 开销显著上升。

### 初始化与 IR 切分

```cpp
bool Init(uint32 block_size,const float *ir,uint32 ir_len);
void Reset();
uint32 GetSegmentSize()const;    ///< = 2×blockSize(FFT 长度),注意不是分区大小
uint32 GetSegmentCount()const;   ///< = ceil(ir_len/blockSize)
```

- `block_size` 内部提升为 2 的幂；传 0 返回 false。
- Init 先裁掉 IR 尾部 |样本|<1e-6 的部分（省计算）；若全部裁光，返回 true 但段数为 0，
  此后 `Process` 输出静音。
- IR 按 blockSize 切段、补零到 2B、Forward 后缓存为 `SplitComplex`；
  Init 返回后调用方的 ir 缓冲即可释放（内部持有的是频谱拷贝）。
- **无内置 IR 文件加载**：wav → 单声道 float 数组由调用方完成
  （如经 AudioAssetManager 解码后取通道数据）。
- 块大小选择：B 越大，每秒频域 MAC（sr·L/B）越低，但单次 FFT 越长；
  B 越小则 FFT 次数与固定开销占比升高。典型取 128–1024。
  `AmbisonicBinauralizer` 直接以 HRIR 长度为 block_size（HRIR 很短，通常单段）。
- 均匀 vs 非均匀：本实现为**均匀分区**（所有段同大小）。非均匀分区（Gardner 式，
  头段小块、尾段大块）未实现——本实现已零算法延迟，非均匀化的收益主要在尾段省 MAC。

### 处理接口

```cpp
void Process(const float *input,float *output,uint32 len);
```

- `len` 任意，内部自动缓冲跨调用拼块；多次小块调用与一次性处理结果一致
  （`examples/convolver_test.cpp` 第 4 项以非对齐块长 123 验证）。
- 未初始化或 IR 为空 → output 全部置零。
- 输出是纯卷积结果（湿信号），干湿混合由调用方完成。
- `Reset()` 释放全部段频谱并清空 overlap/输入缓冲；`Init` 内部先 Reset；析构自动 Reset。
- 不可拷贝/赋值。

### 立体声 / 多声道

`Convolver` 是单声道器件（单入单出），多声道 = 每声道一个实例。
真实使用方 `AmbisonicBinauralizer`（B-Format → 双耳）持有
`Convolver convL[16]` / `convR[16]`（3 阶 3D 最多 16 通道；因不可拷贝而用固定数组），
对每个 B-Format 通道分别卷积左/右耳累积 HRIR 后累加：

```cpp
// AmbisonicBinauralizer::Configure 内(节选)
convL[c].Init(hrir_length,accumulatedHRIR[0][c].begin(),hrir_length);
convR[c].Init(hrir_length,accumulatedHRIR[1][c].begin(),hrir_length);

// AmbisonicBinauralizer::Process 内(节选):每通道卷积后累加到左右耳
convL[c].Process(input_channel.begin(),scratch_l.begin(),samples);
convR[c].Process(input_channel.begin(),scratch_r.begin(),samples);
```

立体声卷积混响：左右 IR 各建一个实例；真立体声（含交叉路径共 4 条 IR）需 4 个实例自行求和。

## 与混响 / 空间音频的关系

| 需求 | 方案 |
|---|---|
| 场景环境混响（洞穴、走廊等预设） | `SpatialAudioWorld::InitReverb` + `SetReverbPreset(AudioReverbPreset)`：OpenAL EFX，113 个官方预设，后端加速，CPU 低 |
| 实测 IR / 精确房间还原 / 逐声源混响 | `Convolver`：样本级 IR 卷积，纯 CPU，响应完全由 IR 决定 |
| HRTF 双耳化 / Ambisonics 耳机解码 | `AmbisonicBinauralizer`（内部即 Convolver + HRIRSphere） |

EFX 预设是参数化近似、监听者级共享；Convolver 可逐声源独立但代价是 CPU。
两者可叠加：EFX 提供环境感，Convolver 处理个别关键声源。

## 频谱分析用法（AudioAnalysis）

`AudioAnalysis.h` 提供另一条独立 FFT 路径：可移植的标量 radix-2 **复数** FFT
（Cooley-Tukey，原地），不经 pffft——分析调用频率低、无需 SIMD；
卷积路径（`AudioFFT` 类）才是性能关键。注意两者不同名：类 `AudioFFT` vs 自由函数 `FFT()`。

```cpp
bool FFT(float *real,float *imag,int n);    ///< n 为 2 的幂;DC 在[0],Nyquist 在[n/2]
bool ComputeMagnitudeSpectrum(const float *samples,int count,
                              float *magnitude,int bin_count);
float ComputeSpectralFlux(const float *current,const float *previous,int bin_count);
float ComputeRMS(const float *samples,int count);
float ComputeRMSdB(const float *samples,int count);     // 另有 ComputePeak / ComputePeakdB

class OnsetDetector
{
public:
    OnsetDetector(float onset_ratio = 1.5f);
    bool Detect(float frame_energy);    ///< 能量 > 前一帧×ratio 判定 onset
    void Reset();
};
```

- `FFT` 满足 Parseval：`sum(|X[k]|²) == n·sum(|x[i]|²)`；参数非法返回 false。
- `ComputeMagnitudeSpectrum`：count 向上取整到 2 的幂补零，输出 |X|/n 归一化幅度
  （DC bin == 信号均值），实际写入 min(bin_count, nfft/2+1) 个 bin；
  矩形窗未加窗，非整数倍频率有泄漏，需减泄漏请调用方先加窗。
- `ComputeSpectralFlux`：相邻两帧幅度谱半波整流正差之和，用于 onset / 节拍检测。

## 完整示例

改编自 `examples/convolver_test.cpp`（FFT 往返 / 单位脉冲 / 流式等价性）：

```cpp
#include <hgl/type/ValueArray.h>
#include <hgl/audio/AudioFFT.h>
#include <hgl/audio/Convolver.h>
#include <hgl/log/Log.h>

using namespace hgl;
using namespace hgl::audio;

int main()
{
    // 1. FFT 往返:Forward → Backward 恢复原信号(Backward 自带 1/N)
    AudioFFT fft;
    fft.Initialize(1024);

    ValueArray<float> in,out;
    in.Resize(1024);
    out.Resize(1024);
    for(int i=0;i<1024;i++)
        in[i]=(i%32<16)?0.5f:-0.5f;          // 方波测试信号

    SplitComplex spec;
    fft.Forward(in.GetData(),spec);          // spec.GetSize() == 1024/2+1
    fft.Backward(out.GetData(),spec);        // out ≈ in,误差 < 1e-4

    // 2. 单位脉冲 IR:卷积输出 = 输入
    Convolver conv;
    const float ir[1]={1.0f};
    if(!conv.Init(512,ir,1))
    {
        GLogError(u8"Convolver 初始化失败");
        return 1;
    }
    GLogInfo(u8"IR 分段数=%u,FFT 段长=%u",conv.GetSegmentCount(),conv.GetSegmentSize());

    conv.Process(in.GetData(),out.GetData(),(uint32)in.GetCount());   // out ≈ in

    // 3. 流式:任意小块多次 Process,结果与一次性处理一致
    Convolver stream;
    stream.Init(256,ir,1);
    int pos=0;
    while(pos<1024)
    {
        const int chunk=(1024-pos<123)?(1024-pos):123;    // 非对齐块长
        stream.Process(in.GetData()+pos,out.GetData()+pos,(uint32)chunk);
        pos+=chunk;
    }
    GLogInfo(u8"流式卷积完成");
    return 0;
}
```

原示例还包含"随机长 IR（2000 点，跨 4 段）与直接时域卷积逐样本对比"的正确性验证，
以及 `hgl::audio::DemoRandom` 生成测试信号，详见源文件。

## 注意事项

- **线程安全**：Convolver / AudioFFT / SplitComplex 均无锁、非线程安全。
  `Init`/`Reset` 不得与 `Process` 并发；一个实例只由一个音频线程使用。
- **头文件注释与实现的差异**：`Convolver.h` 宣称"Process() 期间无分配/锁/API 调用"，
  但当前 `AudioFFT::Forward/Backward` 每次调用都 `pffft_aligned_malloc/free` 两块临时缓冲。
  对齐分配通常很快，但严格 lock-free 的实时线程需留意这一差异。
- **缓冲区生命周期与所有权**：Init 后调用方 ir 可释放；Process 的 input/output 归调用方，
  须保证 len 个样本可读/可写；`SplitComplex::re()/im()` 裸指针仅在下次 Resize/Release 前有效；
  Convolver 不可拷贝，容器中按固定数组或指针持有（见 AmbisonicBinauralizer）。
- **采样率变更**：Convolver 不感知采样率，IR 的时间尺度必须与输入流一致。
  采样率改变时须重采样 IR（见 AudioResampler）并重新 Init；Init/Reset 会清空
  overlap 与输入缓冲，建议控制线程重建新实例后再切换，避免音频线程中途重置。
- **性能估算**（2s IR @48kHz，B=512 → P=188 段，单声道）：
  每秒频域乘加 ≈ sr·L/B = 9×10⁶ 次复数 MAC；块率 ≈ 94 块/秒 → 约 188 次 FFT(1024)/秒；
  远低于直卷积的 4.6×10⁹ 乘加/秒。段频谱内存 ≈ 2×188×513×2×4B ≈ 1.5MB/声道。
  Process 调用粒度越小于 B，每次调用的固定 FFT 开销占比越高。

## 相关手册

- [频谱分析](dsp-analysis.md)
- [空间音频](spatial-audio.md)
- [重采样与混音](resample-mix.md)
- [Ambisonics 与 HRTF](ambisonics-hrtf.md)
- [STL/HGL 边界](stl-hgl-boundary.md)