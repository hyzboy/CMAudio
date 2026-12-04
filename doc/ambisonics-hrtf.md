---
title: "Ambisonics 与 HRTF 双耳渲染"
linkTitle: "Ambisonics 与 HRTF 双耳渲染"
weight: 65
date: 2026-08-15
description: "B-Format 声场编码/旋转/扬声器解码与 HRIR 球面双耳化：AmbisonicSource / Decoder / Binauralizer / HRIRSphere"
draft: false
---

# Ambisonics 与 HRTF 双耳渲染

CMAudio 的 Ambisonics 子系统（`hgl/audio/Ambisonics/`、`hgl/audio/HRTF/`）移植自 Amplitude Audio SDK（Apache 2.0）：1–3 阶 B-Format 声场编码、旋转、扬声器解码与 HRIR 双耳渲染，容器/日志已全部迁移 HGL。

## 概述与数据流

```text
单声道 ─AmbisonicSource(球谐编码)─▶ BFormat（ACN/SN3D，即 AmbiX）
        ─AmbisonicOrientationProcessor(头部旋转，原地)─┬─▶ AmbisonicDecoder ─▶ N 路扬声器馈送
                                                     └─▶ AmbisonicBinauralizer(shelf→HRIR 卷积) ─▶ 左/右耳
```

所有组件继承 `AmbisonicComponent`（`AmbisonicComponent.h`）。通道数：3D 为 `(order+1)^2`（1/2/3 阶 = 4/9/16），2D（`is3D=false`）为 `2*order+1`：

```cpp
uint32 GetOrder()const;  bool Is3D()const;  uint32 GetChannelCount()const;
virtual bool Configure(uint32 _order,bool _is3D);   // 阶数限 1..3，否则返回 false
virtual void Reset()=0;  virtual void Refresh()=0;  // 清状态 / 参数变更后重算系数
```

## 球谐 / ACN / SN3D 与声道约定

声道按 **ACN 排序 + SN3D 归一化**（AmbiX 格式），枚举 `BFormatChannel`（`AmbisonicTypes.h`）：

```cpp
enum class BFormatChannel
{
    W, Y, Z, X,          // 0 阶（W）+ 1 阶（Y/Z/X）
    V, T, R, S, U,       // 2 阶
    Q, O, M, K, L, N, P, // 3 阶
    COUNT };
```

方向用球坐标 `SphericalPosition`（方位角绕 z、仰角弧度、半径）；一阶实球谐基即：

```text
W = 1        Y = cos(elev)·sin(azim)    Z = sin(elev)    X = cos(elev)·cos(azim)
通道 c 的阶数 n = floor(sqrt(c))；FN3D（N3D）= SN3D × sqrt(2n+1)（本模块统一 SN3D）
2D 模式仅保留水平谐波：W, cosφ, sinφ, cos2φ, sin2φ, cos3φ, sin3φ
```

```cpp
struct Vec3 { float x=0.0f,y=0.0f,z=0.0f; };          // HRIR 采样方向
SphericalPosition(float _azimuth,float _elevation,float _radius=1.0f);   // 弧度
static SphericalPosition FromDegrees(float azim_deg,float elev_deg,float r=1.0f);
Vec3 ToCartesian()const;                              // 球坐标 → 笛卡尔
static SphericalPosition ForHRTF(const Vec3 &v);      // HRTF 约定：x 前 y 左 z 上
```

缓冲类型（底层 `hgl::ValueArray<float>` / `hgl::PtrArray`，替代 Amplitude AudioBuffer）：

```cpp
class AudioChannel {                                  // 单声道浮点缓冲
    explicit AudioChannel(uint32 size);  AudioChannel(uint32 size,float value);
    uint32 size()const;  float *begin();  void clear();   // clear() 全零
    float &operator[](uint32 index);
};
class AmbisonicBuffer {                               // 帧 × 通道；拷贝为逐通道深拷贝
    AmbisonicBuffer(uint32 frame_count,uint32 channel_count);
    AudioChannel &GetChannel(uint32 index);           // 亦提供 operator[]
    uint32 GetChannelCount()const;  uint32 GetFrameCount()const;
    void Clear();  AmbisonicBuffer &operator*=(float scalar);
};
```

## BFormat 与阶数

`BFormat`（`BFormat.h`）是声场样本容器，本身不做 DSP；支持 `+= / -= / *=`（BFormat 间逐通道、或标量），可混叠多个声源的编码结果：

```cpp
bool Configure(uint32 _order,bool _is3D,uint32 sample_count);
void CopyStream(const AudioChannel &src,uint32 channel,uint32 sample_count);
void AddStream(const AudioChannel &src,uint32 channel,uint32 sample_count,uint32 offset=0);
float GetSample(uint32 channel,uint32 index)const;  void SetSample(uint32 channel,uint32 index,float sample);
AudioChannel &GetBufferChannel(uint32 channel);       // 另有 GetStream()/GetBuffer()
```

## AmbisonicDecoder：扬声器布局解码

每个扬声器是一个 `AmbisonicSpeaker`，解码即系数加权求和：`feed_j[i] = Σ_c D[j][c]·B_c[i]`。

```cpp
bool Configure(uint32 _order,bool _is3D,SpeakersPreset setUp,uint32 speaker_count=0);
void Process(BFormat *input,uint32 samples,AmbisonicBuffer &output);   // output 通道数=扬声器数
SpeakersPreset GetSpeakerSetUp()const;  uint32 GetSpeakerCount()const;  bool IsLoaded()const;
void  SetSpeakerPosition(uint32 speaker,const SphericalPosition &position);
void  SetSpeakerOrderWeight(uint32 speaker,uint32 _order,float weight);
void  SetSpeakerCoefficient(uint32 speaker,uint32 channel,float coefficient);   // 另有 Get 版本
```

预设布局（`SpeakersPreset`，实现见 `src/Ambisonics/AmbisonicDecoder.cpp`）：

| 预设 | 扬声器数 | 位置（方位角） |
|---|---|---|
| `Mono` | 1 | 0° |
| `Stereo` | 2 | ±30° |
| `Surround_5_1` | 6 | ±30°、±110°、0°（中置）、LFE（半径 0） |
| `Surround_7_1` | 8 | ±30°、±110°、±145°、0°、LFE |
| `CubePoints` | 8 | 立方体顶点：仰角 ±35.2°，方位 -(i·90°+45°) |
| `DodecahedronFaces` | 12 | 赤道均布，每 30° 一个 |
| `LebedevGridOrder26` | 26 | Lebedev 26 点积分栅格方向 |
| `Custom` | 任意 | `Configure` 后逐个 `SetSpeakerPosition` |

- Stereo / 5.1 / 7.1 使用**固定解码系数表**（1/2/3 阶各一张，伪逆能量归一设计），由
  `LoadDecoderPreset()` 写入；LFE 只取 W×0.5；Stereo 表仅覆盖 W/Y（`{0.5, ±1/6}`），高阶为 0。
- 其余布局按扬声器方向实时算球谐系数，每扬声器增益 `1/扬声器数`；`Custom` 位置恰好匹配
  预设时（`DetectSpeakersPreset()`）仍套固定表。改位置/权重后调 `Refresh()`（会重置为预设系数）。

### Lebedev 积分栅格

`src/Ambisonics/lebedev/` 是 vendored lebedev-quadrature（header-only，容器已改
`hgl::ValueArray<double>`，日志 `GLogError`）：八面体对称群展开生成球面采样点与权重：

```text
∫_{S²} f dΩ ≈ 4π · Σ_i w_i · f(x_i, y_i, z_i)，   Σ_i w_i = 1
```

```cpp
namespace lebedev {
    using vec = hgl::ValueArray<double>;
    struct LebedevCoords { vec x; vec y; vec z; vec w; };
    enum class QuadratureOrder : unsigned int { order_6=6, order_14=14, order_26=26, /*…*/ order_5810=5810 };
    LebedevCoords generate_quadrature_points(QuadratureOrder quad_order);   // 枚举值即点数
}   // QuadraturePoints::evaluate_spherical_integral(f) 即按上式求积分
```

解码器取 `order_26` 的 26 个方向作 3 阶虚拟扬声器；双耳化器也用它累积高阶 HRIR（见下文）。

注意：Ambisonics 链路**不使用** `InterpolationType`（`hgl/audio/InterpolationType.h`，
`Linear/Cosine/Cubic/Hermite/EqualPower/Exponential/SCurve`）——那是 SpatialAudioWorld 等的增益
平滑工具；HRIR 方向插值由 `HRIRSphere::SamplingMode` 控制，重采样先走 `AudioResampler`（见[重采样与混音](resample-mix.md)）。

## 方向处理：声场旋转与声源方位

`AmbisonicOrientationProcessor` 原地旋转整个声场（等价头部转动）：ZYX 序欧拉旋转
（alpha 绕 z、beta 绕 y、gamma 绕 x），1/2/3 阶专用公式，三角函数在 `SetOrientation` 预计算：

```cpp
bool Configure(uint32 _order,bool _is3D)override;  const Orientation &GetOrientation()const;
void SetOrientation(float alpha,float beta,float gamma);   // 弧度，内部立即 Refresh
void Process(BFormat *input,uint32 samples);               // 原地；is3D=false 直接返回
```

旋转的是**声场**而非声源：`examples/ambisonics_test.cpp` 验证正前方声源（X=1）经 alpha=+90° 后 Y≈-1（相对听者转到右侧）。声场旋转做头部跟踪可避免重采样 HRIR。

`AmbisonicSource` 把单声道按方位编码进 BFormat（系数=球谐值×阶权重×增益）：

```cpp
bool Configure(uint32 _order,bool _is3D)override;
void SetPosition(const SphericalPosition &_position);       // 立即重算系数（继承自 Entity）
void SetPositionInterpolated(const SphericalPosition &_position,double duration);  // R2 简化：立即生效
void Process(const AudioChannel &input,uint32 samples,BFormat *output)const;       // 覆盖写
void ProcessAccumulate(const AudioChannel &input,uint32 samples,BFormat *output,
                       uint32 offset=0,float _gain=1.0f)const;                     // 累加，可叠多声源
```

## 分频与 shelf：心理声学校准

`AmbisonicShelfFilter` 对双耳化前的声场做按阶高频 shelving（补偿头部遮挡，Bertet et al. 2013）：
Linkwitz-Riley 分频把每通道拆成低通/高通，高通按该通道的阶数 n 乘 max-rE 增益后与低通重组：

```cpp
bool Configure(uint32 _order,bool _is3D,uint32 max_block_size,uint32 sample_rate,float speed_of_sound=343.0f);
void Process(BFormat *buffer,uint32 sample_count);          // 原地；sample_count>max_block_size 时直接返回
const hgl::ValueArray<float> &GetMaxReGains()const;         // 长度 order+1
void SetHighFrequencyGains(const hgl::ValueArray<float> &gains);   // 长度必须为 order+1
float GetCrossoverFrequency()const;
```

```text
分频点：f_c = c·N / (4·r·(N+1)·sin(π/(2N+2)))，r = 0.09 m（平均头半径），c = 声速
3D max-rE：g_n = P_n(cosθ_E)·(N+1)/sqrt(Σ g_n²·(2n+1))，θ_E = 137.9°/(N+1.51)（Zotter & Frank）
2D max-rE：g_n = cos(n·π/(2N+2)) · sqrt((2N+1)/(N+1))（Daniel 2000）
重组：out[i] = g_n·hp[i] + lp[i]    → 低频（含 DC）增益恒为 1
```

`LinkwitzRileyFilter` 是通用多通道分频器：每通道低/高通各两级级联 Butterworth biquad（Q=1/√2，RBJ 系数，Direct Form I，denormal 保护），即 LR4（24 dB/oct）：

```cpp
bool Configure(uint32 channel_count,uint32 sample_rate,float crossover_frequency);  // 要求 fc < sr/2
void Process(const float *const *input,float *const *low_pass_output,float *const *high_pass_output,uint32 sample_count);
void Reset();
```

## 扬声器与实体

`AmbisonicEntity` 是「位置 → 球谐系数」的公共基类（`AmbisonicSource`、`AmbisonicSpeaker` 继承）：

```cpp
void  SetPosition(const SphericalPosition &_position);      // 设置并 Refresh
void  SetGain(float _gain);                                 // 整体增益（乘进系数）
void  SetOrderWeight(uint32 _order,float weight);           // 每阶权重，自动 Refresh
float GetCoefficient(uint32 channel)const;  void SetCoefficient(uint32 channel,float coefficient);
```

`AmbisonicSpeaker::Configure` 默认 0 阶权重 √2（W 通道 SN3D 补偿）；`Process(BFormat *input,uint32 frame_count,AudioChannel &output)` 先清零输出再逐通道乘加。

## HRTF 双耳化

### HRIRSphere：HRIR 数据与球面采样

`HRIRSphere`（`hgl/audio/HRTF/HRIRSphere.h`）是抽象接口，`HRIRSphereImpl` 加载 `.amir` 二进制（小端）：球面三角网格，每顶点一对左右耳 HRIR：

```text
头部："AMIR" magic(4B) + version(u16) + sample_rate/ir_length/vertex_count/index_count(u32×4)
索引：index_count 个 u32（每 3 个一个三角面）；随后逐顶点：
顶点：position(Vec3,3×float) + left_ir/right_ir(各 float×ir_length) + left_delay/right_delay(float)
```

```cpp
enum class SamplingMode { NearestNeighbor, Bilinear };      // 默认 NearestNeighbor
void SetSamplingMode(SamplingMode mode);
virtual uint32 GetIRLength()const=0;  virtual uint32 GetSampleRate()const=0;
virtual void Sample(const Vec3 &direction,float *left_hrir,float *right_hrir)const=0;
bool HRIRSphereImpl::LoadFromFile(const char *utf8_path);   // UTF-8 路径，内部转 OSString
```

采样（`src/HRTF/HRIRSphere.cpp`）：原点沿方向发射线，Möller-Trumbore 求交（线性遍历面，采样在
配置期非实时）得重心坐标：`Bilinear` 重心加权混合三顶点 HRIR，`NearestNeighbor` 取权重最大顶点，
顶点附近（1e-5）直接命中；方向约定 x 前、y 左、z 上。`left/right_delay` 已读入但当前链路未使用
（ITD 由波形自带）；找不到相交面时 `Sample` 不写输出，调用前应清零。

### AmbisonicBinauralizer

双耳化 = 每 B-Format 通道一对「虚拟扬声器累积 HRIR」的卷积和：

```text
out_e[i] = Σ_c (B_c ∗ h_{e,c})[i]，e ∈ {左, 右}
h_{e,c} = Σ_j D[j][c]·(2·floor(√c)+1)·HRIR_e(方向_j)     // (2n+1) 为 SN3D 阶数补偿
```

```cpp
bool Configure(uint32 _order,bool _is3D,uint32 max_block_size,uint32 sample_rate,const HRIRSphere *hrir_sphere);
void Process(BFormat *input,uint32 samples,AmbisonicBuffer &output);   // output 为 2 通道
void Reset()override;                                       // 仅复位 shelf 状态
```

`Configure` 流程：按阶选虚拟扬声器栅格（1 阶 `CubePoints` 8 点、2 阶 `DodecahedronFaces` 12 点、
3 阶 `LebedevGridOrder26` 26 点）→ 逐扬声器采样 HRIR 按解码系数加权累积 → 90° 方位测试声源求
峰值、整体归一化到 0.35 → 每通道初始化左右 `Convolver`（`convL[16]/convR[16]` 固定数组，分区 FFT，
`Init(block_size,ir,ir_len)` / `Process(input,output,len)`，无分配/锁）。`Process` 每块：shelf 校准 → 逐通道左右卷积 → 累加双声道输出。

定位线索由 HRIR 波形自带：**ILD**（耳间级差，头影高频能量差 `20·log10(E_L/E_R)`）与 **IPD/ITD**（耳间相位/时间差），无需显式延迟线；HRIR 长度即滤波长度（典型 64–1024 采样）。

## 完整示例（真实 HRTF 双耳化 + 头部旋转）

基于 `examples/hrir_test.cpp` / `examples/ambisonics_test.cpp` 裁剪，控制台输出改用 HGL 日志：

```cpp
#include <cmath>
#include <hgl/log/Log.h>
#include <hgl/audio/HRTF/HRIRSphere.h>
#include <hgl/audio/Ambisonics/AmbisonicSource.h>
#include <hgl/audio/Ambisonics/AmbisonicOrientationProcessor.h>
#include <hgl/audio/Ambisonics/AmbisonicBinauralizer.h>
using namespace hgl;  using namespace hgl::audio;

void RunBinauralDemo()
{
    HRIRSphereImpl hrir;
    if(!hrir.LoadFromFile("sadie_h12.amir"))            // SADIE II 真人 HRTF 数据
    { GLogError(u8"HRIR 加载失败"); return; }
    hrir.SetSamplingMode(HRIRSphere::SamplingMode::Bilinear);
    GLogInfo(u8"HRIR: %u Hz, IR %u 采样, %u 顶点",
             hrir.GetSampleRate(),hrir.GetIRLength(),hrir.GetVertexCount());
    const uint32 rate=hrir.GetSampleRate(),block=128;
    AmbisonicBinauralizer binaural;
    if(!binaural.Configure(1,true,block,rate,&hrir))    // 1 阶 3D，采样率须与 HRIR 一致
        return;
    AmbisonicSource source;  source.Configure(1,true);
    source.SetPosition(SphericalPosition::FromDegrees(90.0f,0.0f));   // 正左侧声源
    AmbisonicOrientationProcessor rot;  rot.Configure(1,true);        // 头部旋转
    BFormat bf;  bf.Configure(1,true,block);
    AudioChannel mono(block);  AmbisonicBuffer out(block,2);
    for(int frame=0;frame<480;frame++)
    {
        for(uint32 i=0;i<block;i++)
            mono[i]=sinf(2.0f*Amb_PI*440.0f*float(frame*block+i)/float(rate));
        source.Process(mono,block,&bf);
        rot.SetOrientation(0.02f*float(frame),0.0f,0.0f);
        rot.Process(&bf,block);
        binaural.Process(&bf,block,out);                // out[0]=左耳 out[1]=右耳 → 送播放
    }
    float el=0.0f,er=0.0f;
    for(uint32 i=0;i<block;i++){ el+=out[0][i]*out[0][i]; er+=out[1][i]*out[1][i]; }
    GLogInfo(u8"左耳能量=%f 右耳能量=%f",el,er);          // 90° 声源：左耳应明显更响
}
```

扬声器解码路径（`examples/ambisonics_test.cpp`）：

```cpp
AmbisonicDecoder decoder;  decoder.Configure(1,true,SpeakersPreset::Surround_5_1);
AmbisonicBuffer feeds(64,decoder.GetSpeakerCount());    // 6 路馈送
decoder.Process(&bf,64,feeds);                          // feeds[5] 为 LFE（W×0.5）
```

## 注意事项

- **线程安全**：内部无锁，单一音频线程调用；`Configure/Refresh`（HRIR 累积、Lebedev 生成、文件 IO）开销大，只放初始化/加载期，实时线程只调 `Process`。全链路 float。
- **阶数/通道上限**：`Configure` 仅接受 1–3 阶；卷积器固定 16 通道数组，3 阶 3D（16 通道）是上限；`AmbisonicOrientationProcessor` 仅支持 3D 声场。
- **采样率**：HRIR 数据采样率必须与处理采样率一致（内部不重采样），不一致先用 `AudioResampler` 转换；shelf 分频点须低于 sr/2。
- **块大小**：shelf `Process` 在 `sample_count > max_block_size` 时静默跳过；双耳化器 `Process` 每次构造临时双声道 `AmbisonicBuffer`（堆分配），实时链路建议固定块大小。
- **状态复位**：`AmbisonicBinauralizer::Reset()` 只复位 shelf 状态，卷积器历史不清零；需彻底静音时重建对象或等 IR 长度自然衰减。
- **内存所有权**：双耳化器只存 `const HRIRSphere*` 裸指针，调用方保证其生命周期；`LoadFromFile` 成功后重复调用直接返回 true（换文件需换新对象）；`AmbisonicBuffer` 拷贝为深拷贝，`Convolver` 不可拷贝/移动。

## 相关手册

- [空间音频](spatial-audio.md)：SpatialAudioWorld 对象式 3D 音频（与本手册的声场式渲染互补）
- [频谱分析](dsp-analysis.md)：FFT / RMS / 频谱工具
- [重采样与混音](resample-mix.md)：AudioResampler / AudioMixer（采样率匹配、多路混音）
- [STL/HGL 边界](stl-hgl-boundary.md)：本模块容器/日志的 HGL 迁移约定