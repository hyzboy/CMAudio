#pragma once

#include<hgl/CoreType.h>
#include<hgl/type/ValueArray.h>
#include<complex>
#include<cstring>

namespace hgl::audio
{
    /**
    * FFT 分裂复数缓冲（Split-Complex）
    *
    * 将 FFT 结果的实部/虚部分别存在两个连续缓冲中（利于 SIMD 优化）。
    * 移植自 Amplitude Audio SDK（Apache 2.0），原算法源自 HiFi-LoFi FFTConvolver（MIT）。
    */
    class SplitComplex
    {
    public:
        explicit SplitComplex(uint32 initial_size=0)
        {
            Resize(initial_size);
        }

        SplitComplex(const SplitComplex &)=delete;
        SplitComplex &operator=(const SplitComplex &)=delete;

        ~SplitComplex()=default;

        void Release()
        {
            _re.ClearAndDeallocate();
            _im.ClearAndDeallocate();
            _size=0;
        }

        void Resize(uint32 new_size,bool clear=false)
        {
            const uint32 old=(uint32)_re.GetCount();

            _re.Resize((int)new_size);
            _im.Resize((int)new_size);

            // 语义等价 std::vector::resize：新增长的元素值初始化为 0
            const uint32 start=clear?0:old;

            for(uint32 i=start;i<new_size;i++)
            {
                _re[(int)i]=0.0f;
                _im[(int)i]=0.0f;
            }

            _size=new_size;
        }

        void Clear()
        {
            const int count=_re.GetCount();

            for(int i=0;i<count;i++)
            {
                _re[i]=0.0f;
                _im[i]=0.0f;
            }
        }

        void CopyFrom(const SplitComplex &other)
        {
            if(_size>0)
            {
                memcpy(_re.GetData(),other._re.GetData(),_size*sizeof(float));
                memcpy(_im.GetData(),other._im.GetData(),_size*sizeof(float));
            }
        }

        uint32 GetSize()const{return _size;}

        float *re(){return _re.GetData();}
        const float *re()const{return _re.GetData();}

        float *im(){return _im.GetData();}
        const float *im()const{return _im.GetData();}

        std::complex<float> operator[](uint32 index)const
        {
            return std::complex<float>(_re[(int)index],_im[(int)index]);
        }

    private:
        uint32 _size=0;
        hgl::ValueArray<float> _re;
        hgl::ValueArray<float> _im;
    };//class SplitComplex
}//namespace hgl::audio
