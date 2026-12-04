#include<hgl/audio/OfflinePitchShift.h>
#include<hgl/audio/WSOLAShifter.h>
#include<samplerate.h>
#include<cmath>
#include<cstring>

namespace hgl::audio
{
    OfflinePitchShift::OfflinePitchShift()
    {
    }

    bool OfflinePitchShift::Process(const float *in,int in_count,float pitch,float sample_rate,
                                    hgl::ValueArray<float> &out)
    {
        out.Clear();

        if(!in||in_count<=0||sample_rate<=0)
            return false;

        if(pitch<0.5f)pitch=0.5f;
        if(pitch>2.0f)pitch=2.0f;

        // 1. WSOLA 变速（大窗高质量）：stretch=pitch（拉长），频率不变
        WSOLAShifter ws;

        ws.Init(sample_rate,pitch,60.0f,15.0f);

        hgl::ValueArray<float> stretched;

        ws.Process(in,in_count);

        while(ws.GetOutputCount()>0)
        {
            hgl::ValueArray<float> tmp;
            tmp.Resize(4096);

            const int got=ws.ReadOutput(tmp.GetData(),4096);

            if(got<=0)
                break;

            stretched.Add(tmp.GetData(),got);
        }

        if(stretched.empty())
            return false;

        // 2. libsamplerate SINC 重采样：ratio=1/pitch（压缩回，频率 ×pitch）
        const double ratio=1.0/pitch;

        const long in_frames=(long)stretched.GetCount();
        const long out_cap=(long)std::ceil((double)in_frames*ratio)+64;

        hgl::ValueArray<float> out_raw;
        out_raw.Resize((int)out_cap);

        SRC_DATA data;
        data.data_in=stretched.GetData();
        data.data_out=out_raw.GetData();
        data.input_frames=in_frames;
        data.output_frames=out_cap;
        data.end_of_input=1;
        data.src_ratio=ratio;

        const int result=src_simple(&data,SRC_SINC_MEDIUM_QUALITY,1);

        if(result!=0)
            return false;

        const long gen=data.output_frames_gen;

        if(gen<=0)
            return false;

        // 对齐到输入长度（补零/截断），保证与 FormantCorrector 的帧网格一致
        out.Resize(in_count);
        std::memset(out.GetData(),0,(size_t)in_count*sizeof(float));

        const int copy=(gen<(long)in_count)?(int)gen:in_count;

        for(int i=0;i<copy;i++)
            out[i]=out_raw[i];

        return true;
    }
}//namespace hgl::audio
