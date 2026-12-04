// AudioMixerScene City Scene Test
// Loads city_scene.toml configuration and generates a mixed urban environment
#include "DemoConsole.h"
#include <hgl/type/ValueArray.h>
#include <hgl/type/StringList.h>
#include <hgl/utf.h>
#include <hgl/audio/AudioMixerScene.h>
#include "AudioMixerSceneConfig.h"
#include "WavReader.h"
#include "WavWriter.h"

using namespace hgl;
using namespace hgl::audio;

// 以 wav 文件名为键去重：names 与各 wav* 数组按下标一一对应
static int FindWavIndex(const AnsiStringList &names, const AnsiString &file)
{
    for (int i = 0; i < names.GetCount(); ++i)
        if (names[i] == file)
            return i;
    return -1;
}

static void FreeWavCache(hgl::ValueArray<void*> &data)
{
    for (int i = 0; i < data.GetCount(); ++i)
        free(data[i]);
    data.Clear();
}

int main(int argc, char** argv)
{
    const char* configFile = (argc > 1) ? argv[1] : "configs/city_scene.toml";
    const char* outputFile = (argc > 2) ? argv[2] : "output_city_scene.wav";

    hgl::audio::DemoOut() << "AudioMixerScene City Scene Test" << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << "==========================" << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << "Config: " << configFile << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << "Output: " << outputFile << hgl::audio::DemoEndl << hgl::audio::DemoEndl;

    // Load TOML configuration
    SceneConfigData config;
    if (!AudioMixerSceneConfig::Load(configFile, config))
    {
        hgl::audio::DemoErr() << "Error: Failed to load configuration file" << hgl::audio::DemoEndl;
        return 1;
    }

    hgl::audio::DemoOut() << "Configuration loaded:" << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << "  Duration: " << config.duration << " seconds" << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << "  Output: " << config.output.info.sample_rate << " Hz, ";
    hgl::audio::DemoOut() << (config.output.info.bits_per_sample == 16 ? "MONO16" : "MONO8") << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << "  Sources: " << config.sources.GetCount() << hgl::audio::DemoEndl << hgl::audio::DemoEndl;

    // Load all WAV files
    AnsiStringList wavNames;
    hgl::ValueArray<void*> wavData;
    hgl::ValueArray<uint> wavSize;
    hgl::ValueArray<openal::ALenum> wavFormat;
    hgl::ValueArray<uint> wavSampleRate;

    hgl::audio::DemoOut() << "Loading WAV files:" << hgl::audio::DemoEndl;
    for (int s = 0; s < config.sources.GetCount(); ++s)
    {
        const SceneConfigData::SourceConfig* source = config.sources[s];

        if (FindWavIndex(wavNames, source->wavFile) >= 0)
            continue;

        openal::ALenum format;
        void* data;
        uint data_size;
        uint sample_rate;

        hgl::audio::DemoOut() << "  " << source->wavFile << "... ";
        if (!WavReader::Load(source->wavFile.c_str(), &format, &data, &data_size, &sample_rate))
        {
            hgl::audio::DemoErr() << "FAILED" << hgl::audio::DemoEndl;
            hgl::audio::DemoErr() << "Error: Failed to load " << source->wavFile << hgl::audio::DemoEndl;

            // Cleanup already loaded files（WavReader 用 malloc 分配，配对 free）
            FreeWavCache(wavData);

            return 1;
        }

        wavNames.Add(source->wavFile);
        wavData.Add(data);
        wavSize.Add(data_size);
        wavFormat.Add(format);
        wavSampleRate.Add(sample_rate);

        hgl::audio::DemoOut() << "OK (" << data_size << " bytes, " << sample_rate << " Hz)" << hgl::audio::DemoEndl;
    }

    // Create AudioMixerScene
    AudioMixerScene scene;
    scene.SetOutputFormat(config.output.info);

    hgl::audio::DemoOut() << hgl::audio::DemoEndl << "Configuring sources:" << hgl::audio::DemoEndl;
    for (int s = 0; s < config.sources.GetCount(); ++s)
    {
        const SceneConfigData::SourceConfig* source = config.sources[s];
        const int idx = FindWavIndex(wavNames, source->wavFile);

        AudioMixerSourceConfig srcConfig;
        srcConfig.data = wavData[idx];
        srcConfig.info.data_size = wavSize[idx];
        srcConfig.info.channels = (wavFormat[idx] == AL_FORMAT_STEREO16 || wavFormat[idx] == AL_FORMAT_STEREO8 || wavFormat[idx] == AL_FORMAT_STEREO_FLOAT32) ? 2 : 1;
        srcConfig.info.bits_per_sample = (wavFormat[idx] == AL_FORMAT_MONO8 || wavFormat[idx] == AL_FORMAT_STEREO8) ? 8 : 16;
        srcConfig.info.is_float = (wavFormat[idx] == AL_FORMAT_MONO_FLOAT32 || wavFormat[idx] == AL_FORMAT_STEREO_FLOAT32);
        srcConfig.info.sample_rate = wavSampleRate[idx];
        srcConfig.min_count = source->min_count;
        srcConfig.max_count = source->max_count;
        srcConfig.min_interval = source->min_interval;
        srcConfig.max_interval = source->max_interval;
        srcConfig.min_volume = source->min_volume;
        srcConfig.max_volume = source->max_volume;
        srcConfig.min_pitch = source->min_pitch;
        srcConfig.max_pitch = source->max_pitch;

        // 名称转平台字符串（Windows 下为 UTF-16）
        scene.AddSource(ToOSString(source->name.c_str()), srcConfig);

        hgl::audio::DemoOut() << "  " << source->name << ": ";
        hgl::audio::DemoOut() << source->min_count << "-" << source->max_count << " instances, ";
        hgl::audio::DemoOut() << "volume " << source->min_volume << "-" << source->max_volume << ", ";
        hgl::audio::DemoOut() << "pitch " << source->min_pitch << "-" << source->max_pitch << hgl::audio::DemoEndl;
    }

    // Generate scene
    void* outputData;
    uint outputSize;

    hgl::audio::DemoOut() << hgl::audio::DemoEndl << "Generating scene (" << config.duration << " seconds)..." << hgl::audio::DemoEndl;
    if (!scene.GenerateScene(&outputData, &outputSize, config.duration))
    {
        hgl::audio::DemoErr() << "Error: Failed to generate scene" << hgl::audio::DemoEndl;

        // Cleanup
        FreeWavCache(wavData);

        return 1;
    }

    hgl::audio::DemoOut() << "Generated: " << outputSize << " bytes" << hgl::audio::DemoEndl;

    // Write output WAV file
    WavWriter writer;
    if (!writer.Open(outputFile, openal::ToOpenALFormat(config.output.info), config.output.info.sample_rate))
    {
        hgl::audio::DemoErr() << "Error: Failed to create output file" << hgl::audio::DemoEndl;

        // outputData 由 AudioMixerScene 内存池持有，禁止释放
        FreeWavCache(wavData);

        return 1;
    }

    writer.Write(outputData, outputSize);
    writer.Close();

    hgl::audio::DemoOut() << "Output written to: " << outputFile << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << hgl::audio::DemoEndl << "Test completed successfully!" << hgl::audio::DemoEndl;

    // Cleanup（只释放 WavReader 的 malloc 缓冲）
    FreeWavCache(wavData);

    return 0;
}
