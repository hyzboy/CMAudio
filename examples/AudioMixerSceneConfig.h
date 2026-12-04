// AudioMixerScene TOML Configuration Parser
// Simple TOML parser for AudioMixerScene multi-source mixing configuration
// 全部使用 HGL 基础库：AnsiString / ManagedArray / ValueArray / io::FileInputStream
#pragma once

#include <hgl/type/String.h>
#include <hgl/type/StringList.h>
#include <hgl/type/ValueArray.h>
#include <hgl/type/ManagedArray.h>
#include <hgl/io/FileInputStream.h>
#include <hgl/utf.h>
#include <hgl/audio/AudioMixerScene.h>
#include "DemoConsole.h"

namespace hgl
{
    namespace audio
    {
        /**
         * AudioMixerScene configuration loaded from TOML file
         */
        struct SceneConfigData
        {
            struct OutputConfig
            {
                AudioDataInfo info;   // channels/bits_per_sample/is_float/sample_rate
                OutputConfig()
                {
                    info.channels = 1;
                    info.bits_per_sample = 16;
                    info.is_float = false;
                    info.sample_rate = 44100;
                }
            } output;

            struct SourceConfig
            {
                AnsiString name;
                AnsiString wavFile;
                uint min_count = 1;
                uint max_count = 1;
                float min_interval = 0.0f;
                float max_interval = 0.0f;
                float min_volume = 1.0f;
                float max_volume = 1.0f;
                float min_pitch = 1.0f;
                float max_pitch = 1.0f;
            };

            // SourceConfig 含 AnsiString（非平凡可拷贝类型），故用托管指针数组
            hgl::ManagedArray<SourceConfig> sources;
            float duration = 10.0f;
        };

        /**
         * Simple TOML configuration parser for AudioMixerScene
         */
        class AudioMixerSceneConfig
        {
        private:
            static AnsiString Trim(const AnsiString& str)
            {
                return str.Trim();
            }

            static AnsiString UnquoteString(const AnsiString& str)
            {
                const AnsiString s = Trim(str);
                const int len = s.Length();
                if (len >= 2 && s[0] == '"' && s[len - 1] == '"')
                    return s.SubString(1, len - 2);
                return s;
            }

            static int ParseInt(const AnsiString& value)
            {
                int result = 0;
                Trim(value).ToInt(result);
                return result;
            }

            static float ParseFloat(const AnsiString& value)
            {
                float result = 0.0f;
                Trim(value).ToFloat(result);
                return result;
            }

        public:
            /**
             * Load AudioMixerScene configuration from TOML file
             * @param filename Path to TOML configuration file
             * @param config Output configuration data
             * @return true if successful
             */
            static bool Load(const char* filename, SceneConfigData& config)
            {
                io::OpenFileInputStream file(ToOSString(filename));
                if (!file)
                {
                    hgl::audio::DemoErr() << "Error: Cannot open " << filename << hgl::audio::DemoEndl;
                    return false;
                }

                const int64 file_size = file->GetSize();
                if (file_size <= 0)
                    return false;

                hgl::ValueArray<char> raw;
                raw.Resize((int)file_size + 1);

                const int64 read_bytes = file->Read(raw.GetData(), file_size);
                if (read_bytes <= 0)
                    return false;

                const char* text = raw.GetData();
                const int total = (int)read_bytes;

                // 跳过 UTF-8 BOM
                int pos = (total >= 3 && (unsigned char)text[0] == 0xEF
                           && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) ? 3 : 0;

                AnsiString line;
                AnsiString currentSection;
                SceneConfigData::SourceConfig* currentSource = nullptr;
                bool inSourceSection = false;

                while (pos <= total)
                {
                    int nl = -1;
                    for (int i = pos; i < total; ++i)
                    {
                        if (text[i] == '\n') { nl = i; break; }
                    }

                    line = AnsiString(text + pos, ((nl < 0) ? total : nl) - pos);
                    pos = (nl < 0) ? (total + 1) : (nl + 1);

                    line = Trim(line);

                    // Skip empty lines and comments
                    if (line.IsEmpty() || line[0] == '#')
                        continue;

                    // Section header
                    const int line_len = line.Length();
                    if (line[0] == '[' && line[line_len - 1] == ']')
                    {
                        currentSource = nullptr;
                        currentSection = line.SubString(1, line_len - 2);
                        inSourceSection = currentSection.StartsWith("source.");

                        if (inSourceSection)
                        {
                            // Extract source name from section like [source.car]
                            currentSource = config.sources.Create();
                            currentSource->name = currentSection.SubString(7); // Skip "source."
                        }
                        continue;
                    }

                    // Key-value pair
                    const int eqPos = line.FindChar('=');
                    if (eqPos < 0)
                        continue;

                    const AnsiString key = Trim(line.SubString(0, eqPos));
                    const AnsiString value = Trim(line.SubString(eqPos + 1));

                    // Parse based on current section
                    if (currentSection == "output")
                    {
                        if (key == "sample_rate")
                            config.output.info.sample_rate = (uint)ParseInt(value);
                        else if (key == "format")
                        {
                            const AnsiString fmt = UnquoteString(value);
                            if (fmt == "MONO16")
                            {
                                config.output.info.channels = 1;
                                config.output.info.bits_per_sample = 16;
                                config.output.info.is_float = false;
                            }
                            else if (fmt == "MONO8")
                            {
                                config.output.info.channels = 1;
                                config.output.info.bits_per_sample = 8;
                                config.output.info.is_float = false;
                            }
                        }
                    }
                    else if (currentSection == "scene")
                    {
                        if (key == "duration")
                            config.duration = ParseFloat(value);
                    }
                    else if (inSourceSection && currentSource)
                    {
                        if (key == "wav_file")
                            currentSource->wavFile = UnquoteString(value);
                        else if (key == "min_count")
                            currentSource->min_count = (uint)ParseInt(value);
                        else if (key == "max_count")
                            currentSource->max_count = (uint)ParseInt(value);
                        else if (key == "min_interval")
                            currentSource->min_interval = ParseFloat(value);
                        else if (key == "max_interval")
                            currentSource->max_interval = ParseFloat(value);
                        else if (key == "min_volume")
                            currentSource->min_volume = ParseFloat(value);
                        else if (key == "max_volume")
                            currentSource->max_volume = ParseFloat(value);
                        else if (key == "min_pitch")
                            currentSource->min_pitch = ParseFloat(value);
                        else if (key == "max_pitch")
                            currentSource->max_pitch = ParseFloat(value);
                    }
                }

                // sources 由 ManagedArray 托管，Create() 时已按出现顺序入库
                return true;
            }
        };
    } // namespace audio
} // namespace hgl
