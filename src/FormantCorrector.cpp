#include<hgl/audio/FormantCorrector.h>
#include<hgl/audio/AudioAnalysis.h>
#include<cmath>
#include<cstring>

namespace hgl::audio
{
    namespace
    {
        constexpr float FC_PI = 3.14159265358979323846f;

        void FC_IFFT(float *real,float *imag,int n)
        {
            for(int i=0;i<n;i++)
                imag[i]=-imag[i];

            FFT(real,imag,n);

            for(int i=0;i<n;i++)
            {
                imag[i]=-imag[i];
                real[i]/=float(n);
            }
        }

        // cepstral 包络：输入帧频谱 → log 幅度 → IFFT → lifter → FFT → 包络
        void ComputeEnvelope(const float *frame,int N,int half,int n_cep,
                             const float *real_in,const float *imag_in,
                             hgl::ValueArray<float> &env,
                             hgl::ValueArray<float> &cep_real,hgl::ValueArray<float> &cep_imag)
        {
            for(int k=0;k<=half;k++)
                env[k]=std::log(std::sqrt(real_in[k]*real_in[k]+imag_in[k]*imag_in[k])+1.0e-9f);

            for(int k=0;k<=half;k++)
            {
                cep_real[k]=env[k];
                cep_imag[k]=0.0f;
            }

            for(int k=1;k<half;k++)
            {
                cep_real[N-k]=env[k];
                cep_imag[N-k]=0.0f;
            }

            FC_IFFT(cep_real.GetData(),cep_imag.GetData(),N);

            for(int k=n_cep;k<N;k++)
            {
                cep_real[k]=0.0f;
                cep_imag[k]=0.0f;
            }

            FFT(cep_real.GetData(),cep_imag.GetData(),N);

            for(int k=0;k<=half;k++)
                env[k]=cep_real[k];
        }
    }//namespace

    FormantCorrector::FormantCorrector()
    {
    }

    bool FormantCorrector::Process(const float *in,const float *shifted,int count,float sample_rate,
                                   hgl::ValueArray<float> &out)
    {
        out.Clear();

        if(!in||!shifted||count<=0||sample_rate<=0)
            return false;

        const int N=2048;
        const int half=N/2;
        const int hop=N/4;
        const int n_cep=128;

        if(count<N)
        {
            // 太短：直通（无法校正）
            out.Clear();
            out.Add(shifted,count);
            return true;
        }

        // sqrt-Hann 窗
        hgl::ValueArray<float> win;
        win.Resize(N);

        for(int i=0;i<N;i++)
            win[i]=std::sqrt(0.5f-0.5f*std::cos(2.0f*FC_PI*(float)i/(float)(N-1)));

        const int n_frames=(count-N)/hop+1;

        hgl::ValueArray<float> r_in,i_in,r_sh,i_sh,r_out,i_out,env_in,env_sh,cep_r,cep_i;
        r_in.Resize(N); i_in.Resize(N); r_sh.Resize(N); i_sh.Resize(N); r_out.Resize(N); i_out.Resize(N);
        env_in.Resize(half+1); env_sh.Resize(half+1); cep_r.Resize(N); cep_i.Resize(N);

        out.Resize(count+N);
        std::memset(out.GetData(),0,(size_t)(count+N)*sizeof(float));

        int pos_s=0;

        for(int f=0;f<n_frames;f++)
        {
            const int pos=f*hop;

            // 分析原信号帧
            for(int k=0;k<N;k++)
            {
                r_in[k]=in[pos+k]*win[k];
                i_in[k]=0.0f;
            }

            FFT(r_in.GetData(),i_in.GetData(),N);
            ComputeEnvelope(nullptr,N,half,n_cep,r_in.GetData(),i_in.GetData(),env_in,cep_r,cep_i);

            // 分析变调输出帧
            for(int k=0;k<N;k++)
            {
                r_sh[k]=shifted[pos+k]*win[k];
                i_sh[k]=0.0f;
            }

            FFT(r_sh.GetData(),i_sh.GetData(),N);
            ComputeEnvelope(nullptr,N,half,n_cep,r_sh.GetData(),i_sh.GetData(),env_sh,cep_r,cep_i);

            // 幅度整形：Y'' = Y' × clamp(env_in/env_sh)
            for(int k=0;k<=half;k++)
            {
                const float ratio=std::exp(env_in[k]-env_sh[k]);

                float g=ratio;

                if(g>20.0f)g=20.0f;
                if(g<0.05f)g=0.05f;

                r_out[k]=r_sh[k]*g;
                i_out[k]=i_sh[k]*g;
            }

            for(int k=1;k<half;k++)
            {
                r_out[N-k]=r_out[k];
                i_out[N-k]=-i_out[k];
            }

            i_out[0]=0.0f;
            i_out[half]=0.0f;

            FC_IFFT(r_out.GetData(),i_out.GetData(),N);

            for(int k=0;k<N;k++)
                out[pos_s+k]+=r_out[k]*win[k]*0.5f;

            pos_s+=hop;
        }

        out.Resize(count);

        return true;
    }
}//namespace hgl::audio
