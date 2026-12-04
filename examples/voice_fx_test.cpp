// 实时变声器测试（P1）
// 验证 WSOLAShifter（变速不变调）→ LinearResampler（重采样）→ PitchShifter（变调不变速）
// → VoiceChain（效果链 + 预设：None/Robot/Helium/MegaPhone/Chorus）
// 纯内存合成，无需 OpenAL 设备
#include "DemoConsole.h"
#include <cmath>
#include <hgl/type/ValueArray.h>
#include <hgl/audio/WSOLAShifter.h>
#include <hgl/audio/LinearResampler.h>
#include <hgl/audio/PitchShifter.h>
#include <hgl/audio/VoiceChain.h>
#include <hgl/audio/AudioAnalysis.h>

using namespace hgl;
using namespace hgl::audio;

static const float PI = 3.14159265358979323846f;
static int failed = 0;

static void Check(const char *name, bool cond)
{
    hgl::audio::DemoOut() << (cond ? "  [PASS] " : "  [FAIL] ") << name << hgl::audio::DemoEndl;
    if(!cond) ++failed;
}

static void CheckNear(const char *name, float actual, float expected, float tol)
{
    const bool ok = std::fabs(actual - expected) <= tol;
    hgl::audio::DemoOut() << (ok ? "  [PASS] " : "  [FAIL] ") << name << " = " << actual
              << " (期望 " << expected << " ±" << tol << ")" << hgl::audio::DemoEndl;
    if(!ok) ++failed;
}

// 生成 float 正弦
static void GenSine(hgl::ValueArray<float> &out, float freq, float amp, int count, float sr = 48000.0f)
{
    hgl::audio::ResizeZero(out, count);
    for(int i = 0; i < count; i++)
        out[i] = amp * std::sin(2.0f * PI * freq * (float)i / sr);
}

// 主峰频率
static float DominantFreq(const float *samples, int count, float sr)
{
    int nfft = 1;
    while(nfft < count) nfft <<= 1;

    hgl::ValueArray<float> mag;
    mag.Resize(nfft / 2 + 1);
    if(!ComputeMagnitudeSpectrum(samples, count, mag.GetData(), (int)mag.GetCount()))
        return -1.0f;

    int peakBin = 1;
    for(int i = 2; i < (int)mag.GetCount(); i++)
        if(mag[i] > mag[peakBin]) peakBin = i;

    return (float)peakBin * sr / (float)nfft;
}

// 读取某流式处理器的全部输出
static int Drain(void (*process)(const float *, int, void *), void *obj,
                 int (*get_count)(const void *), int (*read)(void *, float *, int),
                 const hgl::ValueArray<float> &in, hgl::ValueArray<float> &out)
{
    out.Clear();
    process(in.GetData(), (int)in.GetCount(), obj);

    while(get_count(obj) > 0)
    {
        hgl::ValueArray<float> tmp;
        tmp.Resize(4096);
        int n = read(obj, tmp.GetData(), 4096);
        if(n <= 0) break;
        out.Add(tmp.GetData(), n);
    }
    return (int)out.GetCount();
}

int main()
{
    hgl::audio::DemoOut() << "Voice FX Test (P1)" << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << "==================" << hgl::audio::DemoEndl;

    const float SR = 48000.0f;
    const int N = 48000;            // 1 秒

    hgl::ValueArray<float> sine;
    GenSine(sine, 1000.0f, 0.5f, N, SR);

    // ===== 1. WSOLAShifter：变速不变调 =====
    {
        WSOLAShifter ws;
        ws.Init(SR, 0.5f);          // 时长减半（快进 2 倍）

        hgl::ValueArray<float> out;
        ws.Process(sine.GetData(), N);
        while(ws.GetOutputCount() > 0)
        {
            hgl::ValueArray<float> tmp;
            tmp.Resize(4096);
            int n = ws.ReadOutput(tmp.GetData(), 4096);
            out.Add(tmp.GetData(), n);
        }

        const int expected = N / 2;      // 24000
        Check("stretch=0.5 输出 ≈ 24000（±20%）", out.GetCount() > (size_t)(expected * 0.8) && out.GetCount() < (size_t)(expected * 1.2));
        hgl::audio::DemoOut() << "    [INFO] 输出样本数 = " << out.GetCount() << hgl::audio::DemoEndl;

        const float f = DominantFreq(out.GetData(), (int)out.GetCount(), SR);
        CheckNear("变速后主频 ≈ 1000Hz（音调不变）", f, 1000.0f, 100.0f);
    }

    // ===== 2. LinearResampler：重采样 =====
    {
        LinearResampler rs;
        rs.Init(SR, 0.5f);          // ratio=输出/输入：0.5 → 时长减半、频率 ×2

        hgl::ValueArray<float> out;
        rs.Process(sine.GetData(), N);
        while(rs.GetOutputCount() > 0)
        {
            hgl::ValueArray<float> tmp;
            tmp.Resize(4096);
            int n = rs.ReadOutput(tmp.GetData(), 4096);
            out.Add(tmp.GetData(), n);
        }

        Check("ratio=0.5 输出 ≈ 24000（±10%）", out.GetCount() > 21600 && out.GetCount() < 26400);
        const float f = DominantFreq(out.GetData(), (int)out.GetCount(), SR);
        CheckNear("重采样 ratio=0.5 后主频 ≈ 2000Hz", f, 2000.0f, 150.0f);
    }

    // ===== 3. PitchShifter：变调不变速 =====
    {
        PitchShifter ps;
        ps.Init(SR, 2.0f);

        hgl::ValueArray<float> out;
        ps.Process(sine.GetData(), N);
        while(ps.GetOutputCount() > 0)
        {
            hgl::ValueArray<float> tmp;
            tmp.Resize(4096);
            int n = ps.ReadOutput(tmp.GetData(), 4096);
            out.Add(tmp.GetData(), n);
        }

        Check("pitch=2 输出 ≈ 48000（时长不变，±15%）", out.GetCount() > 40800 && out.GetCount() < 55200);
        hgl::audio::DemoOut() << "    [INFO] 输出样本数 = " << out.GetCount() << hgl::audio::DemoEndl;
        const float f = DominantFreq(out.GetData(), (int)out.GetCount(), SR);
        CheckNear("pitch=2 主频 ≈ 2000Hz", f, 2000.0f, 150.0f);
    }
    {
        PitchShifter ps;
        ps.Init(SR, 0.5f);

        hgl::ValueArray<float> out;
        ps.Process(sine.GetData(), N);
        while(ps.GetOutputCount() > 0)
        {
            hgl::ValueArray<float> tmp;
            tmp.Resize(4096);
            int n = ps.ReadOutput(tmp.GetData(), 4096);
            out.Add(tmp.GetData(), n);
        }

        const float f = DominantFreq(out.GetData(), (int)out.GetCount(), SR);
        CheckNear("pitch=0.5 主频 ≈ 500Hz", f, 500.0f, 80.0f);
    }

    // ===== 4. VoiceChain 预设 =====
    {
        // None：直通
        {
            VoiceChain vc;
            vc.Init(SR);
            vc.SetPreset(VoicePreset::None);

            hgl::ValueArray<float> out;
            vc.Process(sine.GetData(), N);
            while(vc.GetOutputCount() > 0)
            {
                hgl::ValueArray<float> tmp;
                tmp.Resize(4096);
                int n = vc.ReadOutput(tmp.GetData(), 4096);
                out.Add(tmp.GetData(), n);
            }

            Check("None 输出非零", out.GetCount() > 0);
            const float rms = ComputeRMS(out.GetData(), (int)out.GetCount());
            CheckNear("None RMS ≈ 0.3535（直通）", rms, 0.3535f, 0.05f);
            hgl::audio::DemoOut() << "    [INFO] None 输出 = " << out.GetCount() << " 样本, RMS = " << rms << hgl::audio::DemoEndl;
        }

        // Helium：+12 半音升调
        {
            VoiceChain vc;
            vc.Init(SR);
            vc.SetPreset(VoicePreset::Helium);

            hgl::ValueArray<float> out;
            vc.Process(sine.GetData(), N);
            while(vc.GetOutputCount() > 0)
            {
                hgl::ValueArray<float> tmp;
                tmp.Resize(4096);
                int n = vc.ReadOutput(tmp.GetData(), 4096);
                out.Add(tmp.GetData(), n);
            }

            Check("Helium 输出非零", out.GetCount() > 0);
            const float f = DominantFreq(out.GetData(), (int)out.GetCount(), SR);
            CheckNear("Helium 主频 ≈ 2000Hz（+12 半音）", f, 2000.0f, 200.0f);
        }

        // Robot：环形调制（半波门控）→ 能量显著降低但非零
        {
            VoiceChain vc;
            vc.Init(SR);
            vc.SetPreset(VoicePreset::Robot);

            hgl::ValueArray<float> out;
            vc.Process(sine.GetData(), N);
            while(vc.GetOutputCount() > 0)
            {
                hgl::ValueArray<float> tmp;
                tmp.Resize(4096);
                int n = vc.ReadOutput(tmp.GetData(), 4096);
                out.Add(tmp.GetData(), n);
            }

            const float rms = ComputeRMS(out.GetData(), (int)out.GetCount());
            Check("Robot 输出非零", rms > 0.05f);
            Check("Robot 能量被门控压低（RMS < 0.3）", rms < 0.30f);
            hgl::audio::DemoOut() << "    [INFO] Robot RMS = " << rms << hgl::audio::DemoEndl;
        }

        // MegaPhone：带通 + 压缩
        {
            VoiceChain vc;
            vc.Init(SR);
            vc.SetPreset(VoicePreset::MegaPhone);

            hgl::ValueArray<float> out;
            vc.Process(sine.GetData(), N);
            while(vc.GetOutputCount() > 0)
            {
                hgl::ValueArray<float> tmp;
                tmp.Resize(4096);
                int n = vc.ReadOutput(tmp.GetData(), 4096);
                out.Add(tmp.GetData(), n);
            }

            const float rms = ComputeRMS(out.GetData(), (int)out.GetCount());
            Check("MegaPhone 输出非零（1kHz 带通通过）", rms > 0.1f);
            hgl::audio::DemoOut() << "    [INFO] MegaPhone RMS = " << rms << hgl::audio::DemoEndl;
        }

        // Chorus：轻微升调 + 湿信号
        {
            VoiceChain vc;
            vc.Init(SR);
            vc.SetPreset(VoicePreset::Chorus);

            hgl::ValueArray<float> out;
            vc.Process(sine.GetData(), N);
            while(vc.GetOutputCount() > 0)
            {
                hgl::ValueArray<float> tmp;
                tmp.Resize(4096);
                int n = vc.ReadOutput(tmp.GetData(), 4096);
                out.Add(tmp.GetData(), n);
            }

            Check("Chorus 输出非零", out.GetCount() > 0 && ComputeRMS(out.GetData(), (int)out.GetCount()) > 0.05f);
            const float f = DominantFreq(out.GetData(), (int)out.GetCount(), SR);
            CheckNear("Chorus 主频 ≈ 1100Hz（1.1x 升调）", f, 1100.0f, 200.0f);
        }
    }

    hgl::audio::DemoOut() << hgl::audio::DemoEndl;
    if(failed == 0)
    {
        hgl::audio::DemoOut() << "全部通过" << hgl::audio::DemoEndl;
        return 0;
    }
    hgl::audio::DemoOut() << failed << " 项失败" << hgl::audio::DemoEndl;
    return 1;
}
