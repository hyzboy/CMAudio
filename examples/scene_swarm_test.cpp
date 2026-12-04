// AudioMixerScene Swarm Test
// Loads swarm_scene.toml configuration and generates a bee swarm sound
#include "DemoConsole.h"
#include <hgl/type/ValueArray.h>
#include <hgl/utf.h>
#include <hgl/audio/AudioMixerScene.h>
#include "AudioMixerSceneConfig.h"
#include "WavReader.h"
#include "WavWriter.h"

using namespace hgl;
using namespace hgl::audio;

int main(int argc, char** argv)
{
    const char* configFile = (argc > 1) ? argv[1] : "configs/swarm_scene.toml";
    const char* outputFile = (argc > 2) ? argv[2] : "output_swarm_scene.wav";

    hgl::audio::DemoOut() << "AudioMixerScene Swarm Test" << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << "=====================" << hgl::audio::DemoEndl;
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

    // For swarm, we should only have one source type
    if (config.sources.GetCount() == 0)
    {
        hgl::audio::DemoErr() << "Error: No sources configured" << hgl::audio::DemoEndl;
        return 1;
    }

    const SceneConfigData::SourceConfig* source = config.sources[0];

    // Load WAV file
    openal::ALenum format;
    void* data;
    uint data_size;
    uint sample_rate;

    hgl::audio::DemoOut() << "Loading: " << source->wavFile << "... ";
    if (!WavReader::Load(source->wavFile.c_str(), &format, &data, &data_size, &sample_rate))
    {
        hgl::audio::DemoErr() << "FAILED" << hgl::audio::DemoEndl;
        hgl::audio::DemoErr() << "Error: Failed to load " << source->wavFile << hgl::audio::DemoEndl;
        return 1;
    }
    hgl::audio::DemoOut() << "OK (" << data_size << " bytes, " << sample_rate << " Hz)" << hgl::audio::DemoEndl;

    // Create AudioMixerScene
    AudioMixerScene scene;
    scene.SetOutputFormat(config.output.info);

    AudioMixerSourceConfig srcConfig;
    srcConfig.data = data;
    srcConfig.info.data_size = data_size;
    srcConfig.info.channels = (format == AL_FORMAT_STEREO16 || format == AL_FORMAT_STEREO8 || format == AL_FORMAT_STEREO_FLOAT32) ? 2 : 1;
    srcConfig.info.bits_per_sample = (format == AL_FORMAT_MONO8 || format == AL_FORMAT_STEREO8) ? 8 : 16;
    srcConfig.info.is_float = (format == AL_FORMAT_MONO_FLOAT32 || format == AL_FORMAT_STEREO_FLOAT32);
    srcConfig.info.sample_rate = sample_rate;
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

    hgl::audio::DemoOut() << hgl::audio::DemoEndl << "Swarm configuration:" << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << "  Name: " << source->name << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << "  Instances: " << source->min_count << "-" << source->max_count << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << "  Volume: " << source->min_volume << "-" << source->max_volume << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << "  Pitch: " << source->min_pitch << "-" << source->max_pitch << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << "  (Simulates high-density swarm with " << source->min_count << "-" << source->max_count << " mixed instances)" << hgl::audio::DemoEndl;

    // Generate scene
    void* outputData;
    uint outputSize;

    hgl::audio::DemoOut() << hgl::audio::DemoEndl << "Generating swarm sound (" << config.duration << " seconds)..." << hgl::audio::DemoEndl;
    if (!scene.GenerateScene(&outputData, &outputSize, config.duration))
    {
        hgl::audio::DemoErr() << "Error: Failed to generate scene" << hgl::audio::DemoEndl;
        free(data);
        return 1;
    }

    hgl::audio::DemoOut() << "Generated: " << outputSize << " bytes" << hgl::audio::DemoEndl;

    // Write output WAV file
    WavWriter writer;
    if (!writer.Open(outputFile, openal::ToOpenALFormat(config.output.info), config.output.info.sample_rate))
    {
        hgl::audio::DemoErr() << "Error: Failed to create output file" << hgl::audio::DemoEndl;
        // outputData 由 AudioMixerScene 内存池持有，禁止释放
        free(data);
        return 1;
    }

    writer.Write(outputData, outputSize);
    writer.Close();

    hgl::audio::DemoOut() << "Output written to: " << outputFile << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << hgl::audio::DemoEndl << "Test completed successfully!" << hgl::audio::DemoEndl;

    // Cleanup（只释放 WavReader 的 malloc 缓冲）
    free(data);

    return 0;
}
