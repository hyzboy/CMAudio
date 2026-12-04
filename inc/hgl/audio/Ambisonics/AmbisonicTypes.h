#pragma once

#include<hgl/CoreType.h>
#include<hgl/type/ValueArray.h>
#include<hgl/type/PtrArray.h>
#include<cmath>
#include<cstring>

namespace hgl::audio
{
    // ========================================================================
    // Ambisonics 共享基础类型（R2 移植，源自 Amplitude Audio SDK，Apache 2.0）
    // ========================================================================

    /** B-Format 通道枚举（ACN 排序，SN3D 归一化，AmbiX 格式） */
    enum class BFormatChannel
    {
        W, Y, Z, X,          // 0 阶（W）+ 1 阶（Y/Z/X）
        V, T, R, S, U,       // 2 阶
        Q, O, M, K, L, N, P, // 3 阶
        COUNT
    };

    /** 扬声器布局预设 */
    enum class SpeakersPreset
    {
        Custom=-1,
        Mono,
        Stereo,
        Surround_5_1,
        Surround_7_1,
        CubePoints,
        DodecahedronFaces,
        LebedevGridOrder26,
        COUNT
    };

    inline constexpr float Amb_DegToRad=0.017453292519943295f;   ///< 度→弧度
    inline constexpr float Amb_PI=3.14159265358979323846f;
    inline constexpr float Amb_Epsilon=1e-5f;

    #define AMB_SQUARED(x) ((x)*(x))
    #define AMB_CUBED(x)   ((x)*(x)*(x))

    /** 3D 向量（HRIR 采样方向等，避免引入 GLM 依赖） */
    struct Vec3
    {
        float x=0.0f;
        float y=0.0f;
        float z=0.0f;
    };

    /**
    * 单声道浮点缓冲（对齐通道），替代 Amplitude AudioBufferChannel
    */
    class AudioChannel
    {
    public:
        AudioChannel()=default;
        explicit AudioChannel(uint32 size){resize(size);}
        AudioChannel(uint32 size,float value){resize(size,value);}

        uint32 size()const{return (uint32)_data.GetCount();}

        void resize(uint32 n)
        {
            _data.Resize((int)n);
        }

        void resize(uint32 n,float v)
        {
            const uint32 old=(uint32)_data.GetCount();

            _data.Resize((int)n);

            float *d=_data.GetData();

            for(uint32 i=old;i<n;i++)
                d[i]=v;
        }

        float *begin(){return _data.GetData();}
        const float *begin()const{return _data.GetData();}

        float *end(){return _data.GetData()+_data.GetCount();}
        const float *end()const{return _data.GetData()+_data.GetCount();}

        void clear()
        {
            const uint32 n=(uint32)_data.GetCount();
            float *d=_data.GetData();

            for(uint32 i=0;i<n;i++)
                d[i]=0.0f;
        }

        float &operator[](uint32 index){return _data[(int)index];}
        const float &operator[](uint32 index)const{return _data[(int)index];}

        AudioChannel &operator=(const AudioChannel &channel)
        {
            _data=channel._data;
            return *this;
        }

        AudioChannel &operator+=(const AudioChannel &channel)
        {
            const uint32 n=(uint32)_data.GetCount();

            for(uint32 i=0;i<n;i++)
                _data[(int)i]+=channel._data[(int)i];

            return *this;
        }

        AudioChannel &operator-=(const AudioChannel &channel)
        {
            const uint32 n=(uint32)_data.GetCount();

            for(uint32 i=0;i<n;i++)
                _data[(int)i]-=channel._data[(int)i];

            return *this;
        }

        AudioChannel &operator*=(const AudioChannel &channel)
        {
            const uint32 n=(uint32)_data.GetCount();

            for(uint32 i=0;i<n;i++)
                _data[(int)i]*=channel._data[(int)i];

            return *this;
        }

        AudioChannel &operator*=(float scalar)
        {
            const uint32 n=(uint32)_data.GetCount();

            for(uint32 i=0;i<n;i++)
                _data[(int)i]*=scalar;

            return *this;
        }

    private:
        hgl::ValueArray<float> _data;
    };

    /**
    * 多声道浮点缓冲（帧×通道），替代 Amplitude AudioBuffer
    */
    class AmbisonicBuffer
    {
    public:
        AmbisonicBuffer()=default;

        AmbisonicBuffer(uint32 frame_count,uint32 channel_count)
        {
            _channels.Resize((int)channel_count);

            for(uint32 i=0;i<channel_count;i++)
                _channels[(int)i].resize(frame_count);
        }

        AmbisonicBuffer(AmbisonicBuffer &&other)noexcept=default;
        AmbisonicBuffer &operator=(AmbisonicBuffer &&other)noexcept=default;

        AmbisonicBuffer(const AmbisonicBuffer &other){operator=(other);}

        /** 逐通道深拷贝（hgl::PtrArray 本身禁止拷贝，故此处显式实现） */
        AmbisonicBuffer &operator=(const AmbisonicBuffer &other)
        {
            if(this==&other)
                return *this;

            const uint32 n=other.GetChannelCount();

            _channels.Resize((int)n);

            for(uint32 i=0;i<n;i++)
                _channels[(int)i]=other._channels[(int)i];

            return *this;
        }

        AudioChannel &operator[](uint32 index){return _channels[(int)index];}
        const AudioChannel &operator[](uint32 index)const{return _channels[(int)index];}

        AudioChannel &GetChannel(uint32 index){return _channels[(int)index];}
        const AudioChannel &GetChannel(uint32 index)const{return _channels[(int)index];}

        uint32 GetChannelCount()const{return (uint32)_channels.GetCount();}
        uint32 GetFrameCount()const{return _channels.IsEmpty()?0:_channels[0].size();}

        void Clear()
        {
            for(auto &c:_channels)
                c.clear();
        }

        AmbisonicBuffer &operator*=(float scalar)
        {
            for(auto &c:_channels)
                c*=scalar;

            return *this;
        }

    private:
        hgl::PtrArray<AudioChannel> _channels;
    };

    /**
    * 球坐标位置（方位角/仰角弧度，半径）
    */
    struct SphericalPosition
    {
        float azimuth=0.0f;     ///< 方位角（弧度，绕 z 轴）
        float elevation=0.0f;   ///< 仰角（弧度，绕 x 轴）
        float radius=1.0f;      ///< 半径

        SphericalPosition()=default;

        SphericalPosition(float _azimuth,float _elevation,float _radius=1.0f)
            : azimuth(_azimuth),elevation(_elevation),radius(_radius)
        {}

        static SphericalPosition FromDegrees(float azim_deg,float elev_deg,float r=1.0f)
        {
            return SphericalPosition(azim_deg*Amb_DegToRad,elev_deg*Amb_DegToRad,r);
        }

        void SetAzimuth(float v){azimuth=v;}
        void SetElevation(float v){elevation=v;}
        void SetRadius(float v){radius=v;}

        float GetAzimuth()const{return azimuth;}
        float GetElevation()const{return elevation;}
        float GetRadius()const{return radius;}

        /** 转笛卡尔坐标（HRIR 采样方向用） */
        Vec3 ToCartesian()const
        {
            const float cosElev=std::cos(elevation);
            const float sinElev=std::sin(elevation);
            const float cosAzim=std::cos(azimuth);
            const float sinAzim=std::sin(azimuth);

            return Vec3{radius*cosAzim*cosElev,radius*sinAzim*cosElev,radius*sinElev};
        }

        /** 从笛卡尔坐标构造（HRTF 方向约定：x 前 y 左 z 上） */
        static SphericalPosition ForHRTF(const Vec3 &v)
        {
            const float r=std::sqrt(v.x*v.x+v.y*v.y+v.z*v.z);

            if(r<Amb_Epsilon)
                return SphericalPosition(0.0f,0.0f,1.0f);

            const float elev=std::asin(v.z/r);
            const float azim=std::atan2(v.y,v.x);

            return SphericalPosition(azim,elev,r);
        }
    };

    /**
    * 欧拉角朝向（alpha/beta/gamma，弧度）——声场旋转用
    */
    class Orientation
    {
        float _alpha=0.0f;      ///< 绕 z 轴
        float _beta=0.0f;       ///< 绕 y 轴
        float _gamma=0.0f;      ///< 绕 x 轴

    public:

        Orientation()=default;

        Orientation(float alpha,float beta,float gamma)
            : _alpha(alpha),_beta(beta),_gamma(gamma)
        {}

        void SetOrientation(float alpha,float beta,float gamma)
        {
            _alpha=alpha;
            _beta=beta;
            _gamma=gamma;
        }

        float GetAlpha()const{return _alpha;}
        float GetBeta()const{return _beta;}
        float GetGamma()const{return _gamma;}
    };

    /** 调整浮点数组长度，新增元素填 value（语义等价 std::vector::resize(n,v)） */
    inline void AmbResizeFill(hgl::ValueArray<float> &array,uint32 count,float value)
    {
        const uint32 old=(uint32)array.GetCount();

        array.Resize((int)count);

        float *d=array.GetData();

        for(uint32 i=old;i<count;i++)
            d[i]=value;
    }

    /** 浮点数组整体填值（长度取当前元素数） */
    inline void AmbFill(hgl::ValueArray<float> &array,float value)
    {
        const uint32 n=(uint32)array.GetCount();
        float *d=array.GetData();

        for(uint32 i=0;i<n;i++)
            d[i]=value;
    }

    /** 标量乘累加：result[i] += a[i]*b （长度 len） */
    inline void AmbScalarMultiplyAccumulate(const float *a,float *result,float b,uint32 len)
    {
        for(uint32 i=0;i<len;i++)
            result[i]+=a[i]*b;
    }

    /** 标量乘：result[i] = a[i]*b （长度 len） */
    inline void AmbScalarMultiply(float *result,const float *a,float b,uint32 len)
    {
        for(uint32 i=0;i<len;i++)
            result[i]=a[i]*b;
    }
}//namespace hgl::audio
