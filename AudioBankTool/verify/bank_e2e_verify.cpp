// 端到端验证：真实 WAV → AudioBankWriter 打包 → AudioBank 读回 → AudioPlayer 播放
// 编译为独立 exe（bank_e2e_verify），验证工具导出的 .bank 可被运行时加载播放
#include <hgl/audio/AudioBank.h>
#include <hgl/audio/AudioPlayer.h>
#include <hgl/audio/OpenAL.h>
#include "../../src/AudioDecode.h"
#include <hgl/io/MemoryInputStream.h>
#include <hgl/io/FileInputStream.h>
#include <hgl/io/FileOutputStream.h>
#include <hgl/type/ValueArray.h>
#include <hgl/CoreType.h>
#include <hgl/type/String.h>
#include <hgl/log/Log.h>

#include <cmath>
#include <cstring>

using namespace hgl;
using hgl::audio::AudioBank;
using hgl::audio::AudioBankWriter;
using hgl::audio::AudioFileType;
using hgl::io::MemoryInputStream;

namespace
{
    int failures=0;

    void Check(bool cond,const char *name)
    {
        GLogInfo(u8"  [%s] %s",cond?"PASS":"FAIL",name);
        if(!cond)failures++;
    }

    // 生成 1 秒 440Hz 16bit 单声道正弦 WAV 到文件
    bool GenerateSineWav(const OSString &path)
    {
        constexpr int sample_rate=44100;
        constexpr int seconds=1;
        constexpr int samples=sample_rate*seconds;
        constexpr int data_size=samples*2;

        hgl::io::OpenFileOutputStream fos(path,FileOpenMode::CreateTrunc);
        if(!fos)return false;

        auto WritePOD=[&](const void *p,int n){fos->Write(p,n);};

        // RIFF 头
        WritePOD("RIFF",4);
        uint32 riff_size=36+data_size;
        WritePOD(&riff_size,4);
        WritePOD("WAVE",4);
        WritePOD("fmt ",4);
        uint32 fmt_size=16;
        WritePOD(&fmt_size,4);
        uint16 audio_format=1, channels=1;
        WritePOD(&audio_format,2);
        WritePOD(&channels,2);
        uint32 rate=sample_rate, byte_rate=sample_rate*2;
        WritePOD(&rate,4);
        WritePOD(&byte_rate,4);
        uint16 block_align=2, bits=16;
        WritePOD(&block_align,2);
        WritePOD(&bits,2);
        WritePOD("data",4);
        uint32 ds=data_size;
        WritePOD(&ds,4);

        // 正弦 PCM
        ValueArray<int16> pcm;
        pcm.Resize(samples);
        for(int i=0;i<samples;i++)
        {
            const double t=double(i)/sample_rate;
            pcm[i]=static_cast<int16>(32767*0.5*sin(2.0*3.14159265358979*440.0*t));
        }
        WritePOD(pcm.GetData(),data_size);

        return true;
    }
}//namespace

int main(int,char **)
{
    GLogInfo(u8"== AudioBank 端到端验证（真实 WAV → 打包 → 读回 → 播放）==");

    const OSString wav_path=OS_TEXT("e2e_tone.wav");
    const OSString bank_path=OS_TEXT("e2e_test.bank");

    // 1. 生成真实 WAV
    Check(GenerateSineWav(wav_path),"生成 440Hz 正弦 WAV");

    // 2. 读入内存
    hgl::io::OpenFileInputStream fis(wav_path);
    Check(!!fis,"打开 WAV");
    if(!fis)return 1;

    const int64 wav_size=fis->GetSize();
    ValueArray<uint8> wav_data;
    wav_data.Resize(static_cast<int>(wav_size));
    const int64 rd=fis->Read(wav_data.GetData(),wav_size);
    fis->Close();
    Check(rd==wav_size,"读取 WAV 完整");

    // 3. AudioBankWriter 打包
    {
        AudioBankWriter writer;

        Check(writer.AddEntry(OS_TEXT("sine_440"),OS_TEXT("test"),AudioFileType::Wav,false,0.9f,wav_data.GetData(),static_cast<uint64>(wav_size)),
              "AddEntry 真实 WAV");

        Check(writer.Write(bank_path),"写入 .bank");
        Check(writer.GetEntryCount()==1,"条目数==1");
    }

    // 4. AudioBank 读回
    AudioBank bank;
    Check(bank.Load(bank_path),"Load .bank");

    const hgl::audio::AudioBankEntry *entry=bank.FindEntry(OS_TEXT("sine_440"));
    Check(entry!=nullptr,"FindEntry sine_440");

    const void *bank_data=nullptr;
    if(entry)
    {
        Check(entry->file_type==AudioFileType::Wav,"file_type==Wav");
        Check(entry->gain>0.899f&&entry->gain<0.901f,"gain==0.9");
        Check(!entry->loop,"loop==false");

        bank_data=bank.GetEntryData(entry);
        Check(bank_data!=nullptr,"GetEntryData 非空");
        Check(entry->data_size==static_cast<uint64>(wav_size),"data_size==原始 WAV 大小");

        if(bank_data)
            Check(memcmp(bank_data,wav_data.GetData(),static_cast<size_t>(wav_size))==0,"bank 数据与原始 WAV 字节一致");
    }

    // 5. AudioPlayer 从 bank 内存数据播放（null 后端，无需音频设备）
    {
        Check(openal::InitOpenAL(nullptr,"null",false,false),"InitOpenAL null 后端");
        GLogInfo(u8"  [info] InitOpenAL 完成");

        // 5a. 先手动测解码插件加载链路（定位 Load 崩溃点）
        {
            GLogInfo(u8"  [info] alGenSources=%p alGenBuffers=%p",
                     (void*)openal::alGenSources,(void*)openal::alGenBuffers);

            hgl::audio::AudioPlugInInterface dec{};
            const bool got=hgl::audio::GetAudioInterface(OS_TEXT("Wav"),&dec,nullptr);
            Check(got,"GetAudioInterface 手动加载 Wav 插件");

            GLogInfo(u8"  [info] dec.Open=%p Read=%p Close=%p Clear=%p Load=%p Restart=%p",
                     (void*)dec.Open,(void*)dec.Read,(void*)dec.Close,(void*)dec.Clear,(void*)dec.Load,(void*)dec.Restart);
        }

        hgl::audio::AudioPlayer player;
        GLogInfo(u8"  [info] AudioPlayer 构造完成");

        bool load_ok=false;
        double total_time=0;

        if(entry&&bank_data)
        {
            GLogInfo(u8"  [info] 开始 Load...");
            MemoryInputStream mis(const_cast<uint8*>(reinterpret_cast<const uint8*>(bank_data)),
                                  static_cast<int64>(entry->data_size));
            load_ok=player.Load(&mis,static_cast<int>(entry->data_size),entry->file_type);
            GLogInfo(u8"  [info] Load 返回");
            total_time=player.GetTotalTime();
        }

        Check(load_ok,"AudioPlayer 从 bank 内存数据加载");
        Check(total_time>0.9&&total_time<1.1,"时长≈1 秒（解码正确）");

        if(load_ok)
        {
            player.SetLoop(false);
            player.Play(false);
            Check(player.GetPlayState()==hgl::audio::PlayState::Play||player.GetPlayState()==hgl::audio::PlayState::None,
                  "Play 调用（null 后端状态合法）");
            GLogInfo(u8"  [info] 播放状态=%d 已播=%.3fs",
                     static_cast<int>(player.GetPlayState()),player.GetPlayTime());
        }

        openal::CloseOpenAL();
    }

    GLogInfo(u8"== 结果: %s (%d failures) ==",failures?"FAILED":"ALL PASSED",failures);
    return failures?1:0;
}
