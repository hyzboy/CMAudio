// AudioCapture Test
// 验证录音封装（依赖录音设备；无设备时优雅跳过）
#include "DemoConsole.h"
#include <hgl/platform/Platform.h>
#include <hgl/audio/AudioCapture.h>
#include <hgl/audio/OpenAL.h>

using namespace hgl;
using namespace hgl::audio;

static int failed = 0;

static void Check(const char *name, bool cond)
{
    hgl::audio::DemoOut() << (cond ? "  [PASS] " : "  [FAIL] ") << name << hgl::audio::DemoEndl;
    if(!cond) ++failed;
}

int main()
{
    hgl::audio::DemoOut() << "AudioCapture Test" << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << "=================" << hgl::audio::DemoEndl;

    // 初始化 OpenAL 驱动（加载 alcCapture 系列函数指针，无需播放设备）
    const bool al_ready = openal::InitOpenALDriver(nullptr);
    Check("InitOpenALDriver", al_ready);

    if(!al_ready)
    {
        hgl::audio::DemoOut() << hgl::audio::DemoEndl << "OpenAL 驱动不可用" << hgl::audio::DemoEndl;
        return 1;
    }

    AudioCapture capture;

    Check("初始 !IsOpen", !capture.IsOpen());

    const bool opened = capture.Open(44100, AL_FORMAT_MONO16, 1.0);

    if(!opened)
    {
        hgl::audio::DemoOut() << "  (环境无录音设备，跳过录音功能测试)" << hgl::audio::DemoEndl;
        hgl::audio::DemoOut() << "  跳过（无录音设备）" << hgl::audio::DemoEndl;
        openal::CloseOpenAL();
        return 0;
    }

    Check("Open 成功", opened);
    Check("IsOpen", capture.IsOpen());
    Check("GetSampleRate == 44100", capture.GetSampleRate() == 44100);
    Check("GetBufferSize > 0", capture.GetBufferSize() > 0);

    Check("Start", capture.Start());
    Check("GetAvailableSamples >= 0", capture.GetAvailableSamples() >= 0);

    short buf[1024];
    const int read = capture.ReadSamples(buf, 1024);
    Check("ReadSamples >= 0（不崩溃）", read >= 0);

    Check("Stop", capture.Stop());

    capture.Close();
    Check("Close 后 !IsOpen", !capture.IsOpen());

    openal::CloseOpenAL();

    hgl::audio::DemoOut() << hgl::audio::DemoEndl;
    if(failed == 0)
    {
        hgl::audio::DemoOut() << "全部通过" << hgl::audio::DemoEndl;
        return 0;
    }

    hgl::audio::DemoOut() << failed << " 项失败" << hgl::audio::DemoEndl;
    return 1;
}
