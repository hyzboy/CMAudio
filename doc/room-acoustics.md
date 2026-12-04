---
title: "房间声学"
linkTitle: "房间声学"
weight: 66
date: 2026-08-15
description: "Room 盒形房间建模、Sabine RT60、混响预设与 EFX/X-RAM 边界、频率相关衰减与场景低通"
draft: false
---

# 房间声学

本文聚焦 CMAudio 的室内声学建模与混响实现：`Room` 几何/材质 → 吸声与反射 → 混响参数 →
OpenAL EFX 后端，以及频率相关空气衰减与场景低通。场景管理概览见[空间音频](spatial-audio.md)，本文不重复。

## 概述：室内声学层次

```text
几何层    Room（轴对齐盒：位置 + 半宽/深/高，6 面墙）
材质层    RoomWallMaterial（9 频段吸声系数表，15 种预定义材质）
声学量    反射系数 sqrt(1-α) · Sabine RT60 · 面积加权平均吸声
参数层    Room::ToReverbParams() → AudioReverbParams（EFX 布局）
          AudioReverbPreset（113 个 OpenAL Soft 官方预设）
渲染层    OpenAL EFX：辅助效果槽 + AL_EFFECT_REVERB + per-source 低通滤波
```

`Room`（`inc/hgl/audio/Room.h` + `src/Room.cpp`）是 R4 重构的精简版，无引擎耦合，概念源自
Amplitude Audio SDK 的 Room/Environment（Apache 2.0）。它只做数据建模与参数推导，尚未自动接入场景。

## Room：轴对齐盒形声学空间

坐标用 `Vec3`（`hgl/audio/Ambisonics/AmbisonicTypes.h`，`float x,y,z`，避免 GLM 依赖）。

```cpp
enum class RoomWallMaterialType
{
    Transparent=0, AcousticTile, CarpetOnConcrete, HeavyDrapes, GypsumBoard,
    ConcreteUnpainted, Wood, BrickPainted, FoamPanel, Glass, PlasterSmooth,
    Metal, Marble, WaterSurface, IceSurface, Custom
};
enum class RoomWall { Left=0, Right, Floor, Ceiling, Front, Back, Invalid };
constexpr int kRoomWallCount=6;
```

`Room` 的真实 API（全部头文件内联实现）：

```cpp
Room()=default;
Room(const Vec3 &_location,const Vec3 &_half_dimensions);  // 6 面墙初始化为 ConcreteUnpainted
void SetLocation(const Vec3 &v);       const Vec3 &GetLocation()const;
void SetDimensions(const Vec3 &v);     // 传入全尺寸，内部乘 0.5 存为半尺寸
const Vec3 &GetDimensions()const;      // 注意：返回的是半尺寸
void SetHalfDimensions(const Vec3 &v);
void SetWallMaterial(RoomWall wall,const RoomWallMaterial &material);  // 索引越界忽略
void SetAllWallMaterials(const RoomWallMaterial &material);
const RoomWallMaterial &GetWallMaterial(RoomWall wall)const;
bool  Contains(const Vec3 &point)const;   // 轴对齐盒点包含（边界算室内）
float GetVolume()const;                   // 8·hx·hy·hz
float GetSurfaceArea(RoomWall wall)const;
float GetReflectionCoefficient(RoomWall wall)const;
float GetAverageReflectionCoefficient()const;
float GetRT60()const;                     // Sabine，秒
float GetAverageAbsorption()const;        // 面积加权平均吸声
AudioReverbParams ToReverbParams()const;
```

- 默认半尺寸 `{5,3,2.5}`，即默认房间 10×6×5 m、体积 300 m³；构造函数第二参数是**半尺寸**，`SetDimensions` 才接受全尺寸。
- 默认构造的 `Room` 墙面吸声全 0：反射系数为 1，但 `GetRT60()` 因总吸声 ≤1e-6 返回 0；带参构造则全墙铺混凝土。
- 墙面面积：左/右 = 深×高，上/下 = 宽×深，前/后 = 宽×高（`Invalid` 返回 0）。
- `Contains` 用于听者/音源室内判定（区域即房间）；`Room` 不持有声源/听者，判定由调用方用其坐标完成。

## 材质与吸声系数

```cpp
class RoomWallMaterial
{
public:
    RoomWallMaterial()=default;
    explicit RoomWallMaterial(RoomWallMaterialType type);  // 从系数表拷贝 9 频段
    RoomWallMaterialType GetType()const;
    float GetAbsorption(int band)const;
    const float *GetAbsorption()const;
    void SetAbsorption(int band,float value);              // band∈[0,9) 才生效
    static const float *GetAbsorptionTable(RoomWallMaterialType type);
};
```

- 系数表在 `src/Room.cpp`：15 种材质 × 9 个倍频程频段，注释标注 125/250/500/1k/2k/4k/8k/16k/32k Hz（源自 Amplitude RoomInternalState）。
- `Custom` 无独立表：`GetAbsorptionTable` 对越界索引（含 `Custom`）回退 `kTables[0]`（Transparent，全 1.0）；自定义材质应构造后用 `SetAbsorption` 逐频段覆盖。
- `operator==/!=` 只比较 9 个吸声值，不比较材质类型。
- 例：ConcreteUnpainted = {0.01,0.01,0.02,0.02,0.03,0.04,0.05,0.07,0.09}，FoamPanel = {0.15,0.30,0.45,0.60,0.85,0.90,0.95,0.95,0.90}。

**频段注释不一致（照实说明）**：`Room.h` 类注释写「125Hz-8kHz」，`Room.cpp` 表注释写 125Hz–32kHz；
反射/RT60 取 index 4–6 平均，代码注释称「500Hz-2kHz」，按表推算实为 2k/4k/8k。使用时以**索引**为准。

每面墙反射系数：`avg = (α[4]+α[5]+α[6])/3`，`reflection = min(1, sqrt(1-avg))`。
`GetAverageReflectionCoefficient()` 为 6 面墙算术平均；`GetAverageAbsorption()` 为同频段吸声按面积加权平均。

## 混响时间：Sabine RT60（已实现）

`Room::GetRT60()` 内置 **Sabine 公式**（体积 ≤0 或总吸声 ≤1e-6 时返回 0）：

```text
RT60 = 0.161·V / Σ(α_i·S_i)    （V：体积 m³；α_i：第 i 面墙 index4-6 平均吸声；S_i：面积）
```

**当前实现只有 Sabine，未内置 Eyring（艾琳）公式**，也没有分频段 RT60 曲线、温湿度/空气吸收的
物理 RT60 修正——这些理论扩展在源码中不存在，不要按「应该有」使用。

## Room → EFX 混响参数

`ToReverbParams()` 的映射（源码注释自称「工程近似」）：

| 参数 | 映射 |
|---|---|
| `DecayTime` | clamp(RT60, 0.1, 8.0) |
| `Density` | clamp(12/V, 0, 1)（小房间密度高） |
| `Diffusion` | 0.6 + 0.3·平均反射 |
| `Gain` / `GainHF` / `GainLF` | 0.5 / 0.8+0.2·平均反射 / 1.0 |
| `DecayHFRatio` / `DecayLFRatio` | 1−0.3·平均吸声 / 1.0 |
| `ReflectionsGain` | 0.2 + 0.6·平均反射 |
| `ReflectionsDelay` | clamp(V/343·0.25, 0.01, 0.1)（343 为声速） |
| `LateReverbGain` / `LateReverbDelay` | 0.5+0.4·(1−平均吸声) / ReflectionsDelay·1.5 |
| `EchoTime` / `EchoDepth` | 0.05 / 0.1（固定） |
| `ModulationTime` / `ModulationDepth` | 0.25 / 0（固定） |
| 其余固定值 | AirAbsorptionGainHF=0.994，HFReference=5000，LFReference=250，RoomRolloffFactor=1，DecayHFLimit=1 |

**与场景对接的现状**：`SpatialAudioWorld::SetReverbPreset` 只接受 `AudioReverbPreset` 枚举；
应用任意参数的 `ApplyReverbPreset(const AudioReverbPresetProperties &)` 是 **protected** 成员，
需继承并暴露（先 `InitReverb()`）才能喂入 `Room` 推导的参数，否则选听感最接近的官方预设。
且 `ApplyReverbPreset` 只下发 23 个字段中的 13 个（Density/Diffusion/Gain/GainHF/DecayTime/
DecayHFRatio/ReflectionsGain/Delay/LateReverbGain/Delay/AirAbsorptionGainHF/RoomRolloffFactor/DecayHFLimit），
GainLF、DecayLFRatio、两个 Pan、Echo/Modulation、HF/LFReference 不会写入 OpenAL。

## 混响预设（ReverbPreset.h / ReverbPreset.cpp）

`AudioReverbPreset` 收录全部 **113 个** OpenAL Soft 官方预设（`Generic` … `Smallwaterroom`，含城堡/
工厂/冰宫/空间站/木质/运动场/管道/户外/驾驶/城市等系列），`ENUM_CLASS_RANGE(Generic, Smallwaterroom)`。

```cpp
struct AudioReverbParams        // 与 EFXEAXREVERBPROPERTIES 布局一致，供聚合初始化
{
    float Density, Diffusion, Gain, GainHF, GainLF;
    float DecayTime, DecayHFRatio, DecayLFRatio;
    float ReflectionsGain, ReflectionsDelay, ReflectionsPan[3];
    float LateReverbGain, LateReverbDelay, LateReverbPan[3];
    float EchoTime, EchoDepth, ModulationTime, ModulationDepth;
    float AirAbsorptionGainHF, HFReference, LFReference, RoomRolloffFactor;
    int   DecayHFLimit;
};
struct AudioReverbPresetProperties
{
    u8char name_cn[32];         // 中文名，如 u8"洞穴"
    u8char name_en[32];
    AudioReverbParams params;   // 由 EFX_REVERB_PRESET_* 宏聚合初始化
};
const AudioReverbPresetProperties *GetAudioReverbPresetProperties(AudioReverbPreset preset);
int GetAudioReverbPresetCount();
```

预设表逐条对应 `<hgl/al/efx-presets.h>` 的 `EFX_REVERB_PRESET_*` 宏，非法枚举返回 `nullptr`。
参数含义：`Density` 密度、`Diffusion` 扩散度、`Gain/GainHF/GainLF` 整体/高/低频增益、`DecayTime`
衰减时间（秒）、`DecayHFRatio` 高频衰减比、`ReflectionsGain/Delay` 早期反射、`LateReverbGain/Delay`
后期混响、`AirAbsorptionGainHF` 空气高频吸收、`RoomRolloffFactor` 混响随距离滚降。

场景侧 API（`SpatialAudioWorld.h`，内部 `scene_mutex` 加锁）：

```cpp
bool InitReverb();                              // 建辅助效果槽 + AL_EFFECT_REVERB，默认 Generic
bool SetReverbPreset(AudioReverbPreset preset); // 查表→ApplyReverbPreset→绑定效果槽
bool EnableReverb(bool enable);                 // false 时槽绑定 AL_EFFECT_NULL
void CloseReverb();                             // 删除效果与效果槽
```

每个 world 只有**一个**全局辅助效果槽（`aux_effect_slot`/`reverb_effect`），不是 per-room 多槽混响。

## EFX 扩展边界与降级（src/EFX.cpp）

`namespace openal` 维护 Effect/Filter/AuxiliarySlot 三组函数指针；`CheckEFX(ALCdevice_struct *)`
检测 `ALC_EXT_EFX` 并用 `alGetProcAddress` 逐一加载，任一缺失即返回 false。`InitOpenALDeviceByName`
（OpenAL.cpp）初始化时调用 `CheckXRAM`/`CheckEFX`，结果存静态 `AudioEFX`/`AudioXRAM`，`PutOpenALInfo()`
以 `GLogInfo` 输出「EFX: Supported/No」。EFX 由 OpenAL Soft 在桌面/移动各平台广泛支持。

EFX 不可用时的降级路径（均为源码实际行为）：

- `InitReverb()` 检查 `alGenAuxiliaryEffectSlots`/`alGenEffects` 为空 → 返回 false，干声播放。
- `InitFrequencyAttenuation()`/`EnableFrequencyAttenuation(true)`/`SetSceneLowpass()` 检查 `alGenFilters` 为空 → 返回 false。
- `AudioSource::SetAirAbsorptionFactor` 依赖 EFX 的 `AL_AIR_ABSORPTION_FACTOR`。
- `AudioBuffer` 在解码后、上传前提供 buffer 级 EQ 作为 EFX 缺失兜底（见 AudioBuffer.cpp）。

## X-RAM（src/XRAM.cpp）

X-RAM 是 Creative EAX 的板载内存扩展（`"EAX-RAM"`），用于把 buffer 放进声卡硬件内存
（`AL_STORAGE_AUTOMATIC/HARDWARE/ACCESSIBLE`）。`CheckXRAM` 要求：扩展存在、`eaxSetBufferMode`/
`eaxGetBufferMode` 指针非空、`AL_EAX_RAM_SIZE`/`AL_EAX_RAM_FREE` 等 5 个枚举值全部解析成功。

**现状（照实说明）**：当前源码树没有任何位置加载这两个函数指针（仅初始化为 0 与 `ClearXRAM` 清零），
也没有 buffer 存储模式设置调用点，因此 `CheckXRAM` 实际恒为 false；OpenAL Soft 本身不支持该扩展。
所有 buffer 均按普通软件路径上传，无需调用方做回退处理。可用时 `PutOpenALInfo` 会打印 X-RAM 容量。

## 频率相关空气衰减与场景低通

配置结构（`SpatialAudioWorld.h`）：

```cpp
struct FrequencyAttenuationConfig { bool enable = true; float min_gain_hf = 0.3f; };
struct SceneLowpassConfig         { bool enable = true; float gain = 1.0f; float gain_hf = 1.0f; };

bool InitFrequencyAttenuation();    void CloseFrequencyAttenuation();
bool EnableFrequencyAttenuation(bool enable);
bool SetFrequencyAttenuation(const FrequencyAttenuationConfig &config);
bool EnableSceneLowpass(bool enable);
bool SetSceneLowpass(const float gain,const float gain_hf);
bool SetSceneLowpass(const SceneLowpassConfig &config);
void DisableSceneLowpass();
bool IsSceneLowpassEnabled()const;
```

`UpdateSource` 中的实际计算（per-source `AL_FILTER_LOWPASS` 挂 `AL_DIRECT_FILTER`）：

```text
distance_factor  = clamp((d − ref_distance)/(max_distance − ref_distance), 0, 1)
distance_gain_hf = 1 − distance_factor·(1 − min_gain_hf)     // 仅频率衰减启用时
final_gain       = 场景低通启用 ? scene_lowpass_gain : 1
final_gain_hf    = distance_gain_hf × (场景低通启用 ? scene_lowpass_gain_hf : 1)
```

- 这是**线性距离插值模型**，不是温湿度物理模型，源码中没有温度/湿度参数；需要物理空气吸收时用音源级 `air_absorption_factor`（`AL_AIR_ABSORPTION_FACTOR`，注释范围 0–10，默认 0），两者独立。
- 滤波器按需创建；增益变化超过阈值 0.05（`FREQ_ATTEN_CHANGE_THRESHOLD`）才更新；`min_gain_hf` 默认 0.3（远距离保留 30% 高频）。
- 若 `AudioSource` 自身启用了滤波器（`IsFilterEnabled()`），场景级滤波会让位并删除自己的滤波器。
- 关闭频率衰减/场景低通时：另一功能仍启用则保留滤波器并重置缓存（下帧重算），两者都关则删除全部 per-source 滤波器。

## 完整示例（examples/room_test.cpp）

`examples/room_test.cpp` 是 R4 回响环境验证示例（输出用 `DemoConsole.h` 的 `DemoOut()/DemoEndl`
垫片），四组断言：材质吸声/反射、盒检测、Sabine RT60、参数映射。核心片段（摘自该示例）：

```cpp
#include "DemoConsole.h"
#include <hgl/audio/Room.h>
using namespace hgl;
using namespace hgl::audio;

RoomWallMaterial concrete(RoomWallMaterialType::ConcreteUnpainted);
RoomWallMaterial foam(RoomWallMaterialType::FoamPanel);

Room room(Vec3{0,0,0}, Vec3{5,3,2.5f});   // 10×6×5 m
room.SetAllWallMaterials(concrete);
const float rt60_concrete = room.GetRT60();   // 断言：1s < RT60 < 10s
room.SetAllWallMaterials(foam);
const float rt60_foam = room.GetRT60();       // 断言：RT60 < 1s，且混凝土 > 泡沫板×3
Check("室内点", room.Contains(Vec3{1,1,1}));
Check("室外点", !room.Contains(Vec3{6,0,0}));

AudioReverbParams p = room.ToReverbParams();  // DecayTime≈RT60，各增益∈[0,1]
```

与场景结合的用法示意（真实 API 组合，非 examples 原文；EFX 缺失时按返回值降级）：

```cpp
if(world.InitReverb()) { world.SetReverbPreset(AudioReverbPreset::Stoneroom); world.EnableReverb(true); }
else GLogInfo(u8"EFX 不可用，混响降级为干声");
world.SetFrequencyAttenuation(FrequencyAttenuationConfig{true, 0.3f});
world.SetSceneLowpass(SceneLowpassConfig{true, 1.0f, 0.5f});
```

## 注意事项

- **线程安全**：world 的混响/频率衰减/场景低通等公共 API 内部持 `scene_mutex`；`Room` 是纯数据类无锁，多线程共享需调用方同步；`SpatialAudioSource::Play/Stop/MoveTo` 非线程安全。
- **能力检测**：混响/滤波初始化都返回 bool，EFX 缺失时静默降级为干声，务必检查返回值；设备能力见 `PutOpenALInfo()` 日志。
- **预设 vs 听感**：`ToReverbParams` 是工程近似（Density=12/V、DecayTime 钳位 0.1–8s 等），与真实房间听感有差距；注意 13/23 字段下发限制。
- **性能**：低通更新有 5% 阈值与按需创建；音源按重要性分层更新（每 1/2/5 帧）；避免每帧改场景低通参数（会重置所有音源滤波缓存）。
- **注释陷阱**：吸声频段注释不一致（见材质节）；`GetDimensions` 返回半尺寸；默认构造 `Room` 吸声全 0 导致 RT60=0。

## 相关手册

- [空间音频](spatial-audio.md)
- [卷积与 FFT](convolver-fft.md)
- [Ambisonics 与 HRTF](ambisonics-hrtf.md)
- [音频总线](audio-bus.md)
- [STL/HGL 边界](stl-hgl-boundary.md)