// WAV Resampler Example
// Resamples mono or stereo WAV files
#include "DemoConsole.h"
#include <hgl/type/ValueArray.h>
#include <hgl/type/String.h>
#include <cstring>
#include <hgl/audio/AudioResampler.h>
#include "WavReader.h"
#include "WavWriter.h"

using namespace hgl;
using namespace hgl::audio;

namespace
{
    bool GetFormatInfo(openal::ALenum format, uint16_t& channels, uint16_t& bits_per_sample, openal::ALenum& monoFormat)
    {
        switch(format)
        {
            case AL_FORMAT_MONO8:
                channels = 1;
                bits_per_sample = 8;
                monoFormat = AL_FORMAT_MONO8;
                return true;
            case AL_FORMAT_MONO16:
                channels = 1;
                bits_per_sample = 16;
                monoFormat = AL_FORMAT_MONO16;
                return true;
            case AL_FORMAT_MONO_FLOAT32:
                channels = 1;
                bits_per_sample = 32;
                monoFormat = AL_FORMAT_MONO_FLOAT32;
                return true;
            case AL_FORMAT_STEREO8:
                channels = 2;
                bits_per_sample = 8;
                monoFormat = AL_FORMAT_MONO8;
                return true;
            case AL_FORMAT_STEREO16:
                channels = 2;
                bits_per_sample = 16;
                monoFormat = AL_FORMAT_MONO16;
                return true;
#ifdef AL_FORMAT_STEREO_FLOAT32
            case AL_FORMAT_STEREO_FLOAT32:
                channels = 2;
                bits_per_sample = 32;
                monoFormat = AL_FORMAT_MONO_FLOAT32;
                return true;
#endif
            default:
                return false;
        }
    }

    openal::ALenum MakeStereoFormat(openal::ALenum monoFormat)
    {
        switch(monoFormat)
        {
            case AL_FORMAT_MONO8: return AL_FORMAT_STEREO8;
            case AL_FORMAT_MONO16: return AL_FORMAT_STEREO16;
#ifdef AL_FORMAT_STEREO_FLOAT32
            case AL_FORMAT_MONO_FLOAT32: return AL_FORMAT_STEREO_FLOAT32;
#endif
            default: return 0;
        }
    }

    void SplitStereo(const void* interleaved, uint32_t frameCount, uint16_t bits_per_sample,
                     hgl::ValueArray<uint8_t>& left, hgl::ValueArray<uint8_t>& right)
    {
        uint32_t bytesPerSample = bits_per_sample / 8;
        hgl::audio::ResizeZero(left, frameCount * bytesPerSample);
        hgl::audio::ResizeZero(right, frameCount * bytesPerSample);

        if(bits_per_sample == 16)
        {
            const int16_t* src = static_cast<const int16_t*>(interleaved);
            int16_t* leftDst = reinterpret_cast<int16_t*>(left.GetData());
            int16_t* rightDst = reinterpret_cast<int16_t*>(right.GetData());
            for(uint32_t i = 0; i < frameCount; i++)
            {
                leftDst[i] = src[i * 2];
                rightDst[i] = src[i * 2 + 1];
            }
        }
        else if(bits_per_sample == 8)
        {
            const int8_t* src = static_cast<const int8_t*>(interleaved);
            int8_t* leftDst = reinterpret_cast<int8_t*>(left.GetData());
            int8_t* rightDst = reinterpret_cast<int8_t*>(right.GetData());
            for(uint32_t i = 0; i < frameCount; i++)
            {
                leftDst[i] = src[i * 2];
                rightDst[i] = src[i * 2 + 1];
            }
        }
        else if(bits_per_sample == 32)
        {
            const float* src = static_cast<const float*>(interleaved);
            float* leftDst = reinterpret_cast<float*>(left.GetData());
            float* rightDst = reinterpret_cast<float*>(right.GetData());
            for(uint32_t i = 0; i < frameCount; i++)
            {
                leftDst[i] = src[i * 2];
                rightDst[i] = src[i * 2 + 1];
            }
        }
    }

    void InterleaveStereo(const void* leftData, const void* rightData, uint32_t frameCount, uint16_t bits_per_sample,
                          hgl::ValueArray<uint8_t>& output)
    {
        uint32_t bytesPerSample = bits_per_sample / 8;
        hgl::audio::ResizeZero(output, frameCount * bytesPerSample * 2);

        if(bits_per_sample == 16)
        {
            const int16_t* leftSrc = static_cast<const int16_t*>(leftData);
            const int16_t* rightSrc = static_cast<const int16_t*>(rightData);
            int16_t* dst = reinterpret_cast<int16_t*>(output.GetData());
            for(uint32_t i = 0; i < frameCount; i++)
            {
                dst[i * 2] = leftSrc[i];
                dst[i * 2 + 1] = rightSrc[i];
            }
        }
        else if(bits_per_sample == 8)
        {
            const int8_t* leftSrc = static_cast<const int8_t*>(leftData);
            const int8_t* rightSrc = static_cast<const int8_t*>(rightData);
            int8_t* dst = reinterpret_cast<int8_t*>(output.GetData());
            for(uint32_t i = 0; i < frameCount; i++)
            {
                dst[i * 2] = leftSrc[i];
                dst[i * 2 + 1] = rightSrc[i];
            }
        }
        else if(bits_per_sample == 32)
        {
            const float* leftSrc = static_cast<const float*>(leftData);
            const float* rightSrc = static_cast<const float*>(rightData);
            float* dst = reinterpret_cast<float*>(output.GetData());
            for(uint32_t i = 0; i < frameCount; i++)
            {
                dst[i * 2] = leftSrc[i];
                dst[i * 2 + 1] = rightSrc[i];
            }
        }
    }
}

int main(int argc, char** argv)
{
    if(argc < 4)
    {
        hgl::audio::DemoOut() << "Usage: wav_resample <input.wav> <output.wav> <target_sample_rate> [linear|sinc]\n";
        return 1;
    }

    const char* inputFile = argv[1];
    const char* outputFile = argv[2];
    uint32_t targetRate = 0;
    AnsiString(argv[3]).ToUint(targetRate);
    ResampleQuality quality = ResampleQuality::Linear;

    if(argc >= 5)
    {
        if(AnsiString(argv[4]) == "sinc")
            quality = ResampleQuality::SincFastest;
    }

    openal::ALenum format = 0;
    void* data = nullptr;
    uint32_t size = 0;
    uint32_t sample_rate = 0;

    if(!WavReader::Load(inputFile, &format, &data, &size, &sample_rate))
    {
        hgl::audio::DemoErr() << "Failed to load WAV: " << inputFile << "\n";
        return 1;
    }

    uint16_t channels = 0;
    uint16_t bits_per_sample = 0;
    openal::ALenum monoFormat = 0;
    if(!GetFormatInfo(format, channels, bits_per_sample, monoFormat))
    {
        hgl::audio::DemoErr() << "Unsupported format in input WAV\n";
        free(data);
        return 1;
    }

    if(targetRate == 0)
    {
        hgl::audio::DemoErr() << "Invalid target sample rate\n";
        free(data);
        return 1;
    }

    void* outData = nullptr;
    uint32_t outSize = 0;
    openal::ALenum output_format = format;

    AudioDataInfo inputInfo;
    inputInfo.sample_rate = sample_rate;
    inputInfo.channels = channels;
    inputInfo.bits_per_sample = bits_per_sample;
    inputInfo.is_float = (bits_per_sample == 32);

    AudioDataInfo monoInfo = inputInfo;
    monoInfo.channels = 1;

    if(channels == 1)
    {
        if(!ResampleMono(data, (uint)size, inputInfo, targetRate, monoInfo, quality, &outData, &outSize))
        {
            hgl::audio::DemoErr() << "Resample failed\n";
            free(data);
            return 1;
        }
    }
    else
    {
        uint32_t bytesPerSample = bits_per_sample / 8;
        uint32_t frameCount = size / (bytesPerSample * 2);

        hgl::ValueArray<uint8_t> left;
        hgl::ValueArray<uint8_t> right;
        SplitStereo(data, frameCount, bits_per_sample, left, right);

        void* leftOut = nullptr;
        void* rightOut = nullptr;
        uint32_t leftOutSize = 0;
        uint32_t rightOutSize = 0;

        if(!ResampleMono(left.GetData(), (uint)left.GetCount(), inputInfo, targetRate, monoInfo, quality, &leftOut, &leftOutSize))
        {
            hgl::audio::DemoErr() << "Left channel resample failed\n";
            free(data);
            return 1;
        }

        if(!ResampleMono(right.GetData(), (uint)right.GetCount(), inputInfo, targetRate, monoInfo, quality, &rightOut, &rightOutSize))
        {
            hgl::audio::DemoErr() << "Right channel resample failed\n";
            delete[] (char*)leftOut;
            free(data);
            return 1;
        }

        uint32_t leftFrames = leftOutSize / bytesPerSample;
        uint32_t rightFrames = rightOutSize / bytesPerSample;
        uint32_t outFrames = (leftFrames < rightFrames) ? leftFrames : rightFrames;

        hgl::ValueArray<uint8_t> interleaved;
        InterleaveStereo(leftOut, rightOut, outFrames, bits_per_sample, interleaved);

        outSize = (uint32_t)interleaved.GetCount();
        outData = new uint8_t[outSize];
        memcpy(outData, interleaved.GetData(), outSize);

        delete[] (char*)leftOut;
        delete[] (char*)rightOut;
    }

    WavWriter writer;
    if(!writer.Open(outputFile, output_format, targetRate))
    {
        hgl::audio::DemoErr() << "Failed to open output WAV\n";
        delete[] (char*)outData;
        free(data);
        return 1;
    }

    if(!writer.Write(outData, outSize))
    {
        hgl::audio::DemoErr() << "Failed to write WAV data\n";
        delete[] (char*)outData;
        free(data);
        return 1;
    }

    writer.Close();

    delete[] (char*)outData;
    free(data);

    hgl::audio::DemoOut() << "Resampled to " << targetRate << " Hz: " << outputFile << "\n";
    return 0;
}
