// AudioMixer Basic Test
// Reads a single WAV file, creates multiple tracks with variations, and outputs mixed WAV
#include "DemoConsole.h"
#include <hgl/audio/AudioMixer.h>
#include "WavReader.h"
#include "WavWriter.h"

using namespace hgl;
using namespace hgl::audio;

int main(int argc, char** argv)
{
    const char* inputFile = (argc > 1) ? argv[1] : "wav_samples/car_small.wav";
    const char* outputFile = (argc > 2) ? argv[2] : "output_mixer_basic.wav";

    hgl::audio::DemoOut() << "AudioMixer Basic Test" << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << "=====================" << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << "Input:  " << inputFile << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << "Output: " << outputFile << hgl::audio::DemoEndl << hgl::audio::DemoEndl;

    // Load input WAV file
    openal::ALenum format;
    void* data;
    uint data_size;
    uint sample_rate;

    if (!WavReader::Load(inputFile, &format, &data, &data_size, &sample_rate))
    {
        hgl::audio::DemoErr() << "Error: Failed to load " << inputFile << hgl::audio::DemoEndl;
        hgl::audio::DemoErr() << "Please ensure wav_samples directory contains the required files." << hgl::audio::DemoEndl;
        return 1;
    }

    hgl::audio::DemoOut() << "Loaded: " << data_size << " bytes, ";
    hgl::audio::DemoOut() << sample_rate << " Hz, ";
    hgl::audio::DemoOut() << (format == AL_FORMAT_MONO8 ? "MONO8" : "MONO16") << hgl::audio::DemoEndl;

    // Create mixer and add source
    AudioMixer mixer;
    int source_index = mixer.AddSourceAudio(data, data_size, format, sample_rate);
    if(source_index < 0)
    {
        hgl::audio::DemoErr() << "Error: Failed to add source audio" << hgl::audio::DemoEndl;
        free(data);
        return 1;
    }

    // Optional: Configure mixer settings
    // MixerConfig config;
    // config.use_soft_clipper = true;  // Use tanh-based soft clipping instead of hard clipping
    // config.use_dither = true;       // Use TPDF dither when converting float32->int16 (reduces quantization noise)
    // mixer.SetConfig(config);

    // Add multiple tracks with different parameters
    hgl::audio::DemoOut() << hgl::audio::DemoEndl << "Adding tracks:" << hgl::audio::DemoEndl;

    // Track 1: Original
    mixer.AddTrack(source_index, 0.0f, 1.0f, 1.0f);
    hgl::audio::DemoOut() << "  Track 1: offset=0.0s,  volume=1.0,  pitch=1.0   (original)" << hgl::audio::DemoEndl;

    // Track 2: Slightly delayed, quieter, lower pitch
    mixer.AddTrack(source_index, 0.5f, 0.7f, 0.95f);
    hgl::audio::DemoOut() << "  Track 2: offset=0.5s,  volume=0.7,  pitch=0.95  (delayed, quieter)" << hgl::audio::DemoEndl;

    // Track 3: More delay, medium volume, higher pitch
    mixer.AddTrack(source_index, 1.2f, 0.6f, 1.05f);
    hgl::audio::DemoOut() << "  Track 3: offset=1.2s,  volume=0.6,  pitch=1.05  (more delay)" << hgl::audio::DemoEndl;

    // Track 4: Far away, very quiet, lower pitch
    mixer.AddTrack(source_index, 2.0f, 0.4f, 0.9f);
    hgl::audio::DemoOut() << "  Track 4: offset=2.0s,  volume=0.4,  pitch=0.9   (distant)" << hgl::audio::DemoEndl;

    // Mix audio (5 seconds)
    void* outputData;
    uint outputSize;

    hgl::audio::DemoOut() << hgl::audio::DemoEndl << "Mixing audio (5 seconds)..." << hgl::audio::DemoEndl;
    if (!mixer.Mix(&outputData, &outputSize, 5.0f))
    {
        hgl::audio::DemoErr() << "Error: Failed to mix audio" << hgl::audio::DemoEndl;
        free(data);
        return 1;
    }

    hgl::audio::DemoOut() << "Mixed: " << outputSize << " bytes" << hgl::audio::DemoEndl;

    // Write output WAV file
    WavWriter writer;
    if (!writer.Open(outputFile, AL_FORMAT_MONO16, sample_rate))
    {
        hgl::audio::DemoErr() << "Error: Failed to create output file" << hgl::audio::DemoEndl;
        delete[] (char*)outputData;
        free(data);
        return 1;
    }

    writer.Write(outputData, outputSize);
    writer.Close();

    hgl::audio::DemoOut() << "Output written to: " << outputFile << hgl::audio::DemoEndl;
    hgl::audio::DemoOut() << hgl::audio::DemoEndl << "Test completed successfully!" << hgl::audio::DemoEndl;

    // Cleanup
    delete[] (char*)outputData;
    free(data);

    return 0;
}
