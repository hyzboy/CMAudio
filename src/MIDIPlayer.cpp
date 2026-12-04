#include<hgl/audio/MIDIPlayer.h>
#include<hgl/log/Log.h>
#include<hgl/plugin/PlugIn.h>
#include<hgl/io/MemoryInputStream.h>
#include<hgl/io/FileInputStream.h>
#include"AudioDecode.h"

using namespace openal;

namespace hgl::audio
{
    void MIDIPlayer::InitPrivate()
    {
        if(!alGenSources)
        {
            LogError(OS_TEXT("OpenAL/EE 还未初始化!"));
            return;
        }

        fade_in_time=0;
        fade_out_time=0;

        gain=1.0;

        audio_ptr=nullptr;

        audio_data=nullptr;
        audio_data_size=0;

        audio_buffer=nullptr;
        audio_buffer_size=0;

        decoder=nullptr;
        midi_config=nullptr;
        midi_channels=nullptr;

        play_state=MIDIPlayState::None;

        total_time=0;

        if(!audiosource.Create())return;

        audiosource.SetLoop(false);

        source_id=audiosource.GetIndex();

        alGenBuffers(3,al_buffers);
    }

    MIDIPlayer::MIDIPlayer()
    {
        InitPrivate();
    }

    MIDIPlayer::MIDIPlayer(const os_char *filename)
    {
        InitPrivate();

        if(filename)
            Load(filename);
    }

    MIDIPlayer::~MIDIPlayer()
    {
        SAFE_CLEAR(decoder);

        if(!audio_data)return;

        Clear();

        alDeleteBuffers(3,al_buffers);

        SAFE_CLEAR_ARRAY(audio_buffer);
    }

    bool MIDIPlayer::LoadMIDI(const os_char *filename)
    {
        // 强制使用MIDI解码器
        const os_char *plugin_name=OS_TEXT("Timidity");

        decoder=new AudioPlugInInterface;

        if (!GetAudioInterface(plugin_name, decoder, nullptr))
        {
            delete decoder;
            decoder=nullptr;

            LogError(OS_TEXT("无法加载MIDI解码插件：Timidity"));
            return(false);
        }

        // 获取MIDI配置接口
        if(GetAudioMidiInterface(plugin_name, &midi_config_storage))
        {
            midi_config = &midi_config_storage;
        }
        else
        {
            midi_config = nullptr;
            LogWarning(OS_TEXT("MIDI配置接口不可用"));
        }

        // 获取MIDI通道接口
        if(GetAudioMidiChannelInterface(plugin_name, &midi_channels_storage))
        {
            midi_channels = &midi_channels_storage;
        }
        else
        {
            midi_channels = nullptr;
            LogWarning(OS_TEXT("MIDI通道控制接口不可用"));
        }

        {
            double open_total_time=0;

            audio_ptr=decoder->Open(audio_data,audio_data_size,&al_format,&sample_rate,&open_total_time);

            total_time=open_total_time;

            if(!audio_ptr)
            {
                LogError(OS_TEXT("MIDI文件打开失败：") + OSString(filename));
                return(false);
            }

            audio_buffer_size=(AudioTime(al_format,sample_rate)+9)/10;        // 1/10 秒

            if(audio_buffer)
                delete[] audio_buffer;

            audio_buffer=new char[audio_buffer_size];

            wait_time=0.1;

            if(wait_time>total_time.load()/3.0f)
                wait_time=total_time.load()/10.0f;

            return(true);
        }
    }

    bool MIDIPlayer::LoadMIDI(io::InputStream *stream,int size)
    {
        if(!alGenBuffers)return(false);
        if(!stream)return(false);
        if(size<=0)return(false);

        Clear();

        audio_data=new ALbyte[size];

        stream->Read(audio_data,size);

        audio_data_size=size;

        return LoadMIDI(OS_TEXT(""));
    }

    /**
    * 从文件中加载MIDI数据
    * @param filename MIDI文件名称
    * @return 是否加载成功
    */
    bool MIDIPlayer::Load(const os_char *filename)
    {
        if(!alGenBuffers)return(false);
        if(!filename||!(*filename))return(false);

        io::OpenFileInputStream file_stream(filename);

        if(!file_stream)
        {
            LogError(OS_TEXT("无法打开MIDI文件：") + OSString(filename));
            return(false);
        }

        return Load(file_stream,file_stream->Available());
    }

    /**
    * 从流中加载MIDI数据
    * @param stream 要加载数据的流
    * @param size MIDI数据长度
    * @return 是否加载成功
    */
    bool MIDIPlayer::Load(io::InputStream *stream,int size)
    {
        return LoadMIDI(stream,size);
    }

    void MIDIPlayer::Clear()
    {
        Stop();

        if(decoder&&audio_ptr)
            decoder->Close(audio_ptr);

        SAFE_CLEAR_ARRAY(audio_data);
        SAFE_CLEAR_ARRAY(audio_buffer);

        audio_ptr=nullptr;
        midi_config=nullptr;
        midi_channels=nullptr;

        total_time=0;
    }

    bool MIDIPlayer::IsLoop()
    {
        lock.Lock();
        bool rv=loop.load();
        lock.Unlock();

        return(rv);
    }

    void MIDIPlayer::SetLoop(bool val)
    {
        lock.Lock();
        loop=val;
        lock.Unlock();
    }

    bool MIDIPlayer::ReadData(ALuint n)
    {
        if(!decoder)return(false);

        uint size;

        size=decoder->Read(audio_ptr,audio_buffer,audio_buffer_size);

        if(size)
        {
            alBufferData(n,al_format,audio_buffer,size,sample_rate);

            if(alLastError())return(false);

            return(true);
        }

        return(false);
    }

    bool MIDIPlayer::Playback()
    {
        if(!audio_data)return(false);
        if(!decoder)return(false);

        alSourceStop(source_id);
        ClearBuffer();
        decoder->Restart(audio_ptr);

        int count=0;

        audio_buffer_count=0;

        if(ReadData(al_buffers[0]))
        {
            count++;

            if(ReadData(al_buffers[1]))
                count++;

            if(ReadData(al_buffers[2]))
                count++;

            alSourceQueueBuffers(source_id,count,al_buffers);
            alSourcePlay(source_id);
            start_time=GetTimeSec();

            play_state=MIDIPlayState::Play;
            return(true);
        }
        else
        {
            play_state=MIDIPlayState::Exit;

            return(false);
        }
    }

    /**
    * 开始播放MIDI
    * @param _loop 是否循环播放
    */
    void MIDIPlayer::Play(bool _loop)
    {
        if(!audio_data)return;

        lock.Lock();

        loop=_loop;

        // Pause 期间线程仍在轮询，无需重启；自然结束后线程已退出，
        // 而 CMCore 的 Thread 必须先 Join 回收句柄才能重新 Start，否则再次播放没有工作线程推进缓冲区。
        if(!Thread::IsRunning())
        {
            if(play_state.load()==MIDIPlayState::Exit)
                play_state=MIDIPlayState::Play;         // 新线程首轮看到 Exit 会立刻退出

            Thread::Join();

            Start();
        }

        Playback();

        lock.Unlock();
    }

    /**
    * 停止播放
    */
    void MIDIPlayer::Stop()
    {
        if(!audio_data)return;

        lock.Lock();

        if(Thread::IsRunning())
            play_state=MIDIPlayState::Exit;

        lock.Unlock();

        Thread::StopAndJoin();

        play_state=MIDIPlayState::None;
    }

    /**
    * 暂停播放
    */
    void MIDIPlayer::Pause()
    {
        if(!audio_data)return;

        lock.Lock();

        if(play_state.load()==MIDIPlayState::Play)
            play_state=MIDIPlayState::Pause;

        lock.Unlock();
    }

    /**
    * 继续播放
    */
    void MIDIPlayer::Resume()
    {
        if(!audio_data)return;

        lock.Lock();

        if(play_state.load()==MIDIPlayState::Pause)
        {
            play_state=MIDIPlayState::Play;

            // 线程还活着时由它自己轮询到 Play 即可；已退出（如自然结束后再 Pause）才需要重启
            if(!Thread::IsRunning())
            {
                Thread::Join();

                Thread::Start();
            }
        }

        lock.Unlock();
    }

    void MIDIPlayer::ClearBuffer()
    {
        ALint queued = 0;

        while(alGetSourcei(source_id,AL_BUFFERS_QUEUED,&queued),queued > 0)
        {
            ALuint n;
            alSourceUnqueueBuffers(source_id,1,&n);
            --queued;
        }
    }

    bool MIDIPlayer::UpdateBuffer()
    {
        int processed=0;
        bool active=true;

        alGetSourcei(source_id,AL_BUFFERS_PROCESSED,&processed);

        while(processed--)
        {
            ALuint n;

            alSourceUnqueueBuffers(source_id,1,&n);

            if(!ReadData(n))
            {
                active=false;
            }
            else
            {
                alSourceQueueBuffers(source_id,1,&n);
            }

            ++audio_buffer_count;
        }

        return active;
    }

    bool MIDIPlayer::Execute()
    {
        while(true)
        {
            lock.Lock();

            if(play_state.load()==MIDIPlayState::Exit)
            {
                alSourceStop(source_id);
                ClearBuffer();

                lock.Unlock();
                return(false);
            }

            if(play_state.load()==MIDIPlayState::Pause)
            {
                alSourcePause(source_id);

                lock.Unlock();

                SleepSecond(wait_time);
                continue;
            }

            if(play_state.load()==MIDIPlayState::Play)
            {
                if(!UpdateBuffer())
                {
                    if(loop.load())
                    {
                        Playback();
                    }
                    else
                    {
                        play_state=MIDIPlayState::Exit;
                        lock.Unlock();
                        return(false);
                    }
                }

                // 处理自动增益
                if(gain_ramp.active)
                {
                    const double cur_time=GetTimeSec();
                    float g;

                    if(!gain_ramp.Evaluate(cur_time,g))
                    {
                        audiosource.SetGain(gain_ramp.end_gain);
                    }
                    else
                    {
                        audiosource.SetGain(g);
                    }
                }

                // 处理淡入淡出
                if(fade_in_time>0||fade_out_time>0)
                {
                    const double cur_pos=GetPlayTime();

                    audiosource.SetGain(float(FadeFactor(cur_pos,fade_in_time,fade_out_time,total_time.load())*gain));
                }
            }

            lock.Unlock();

            SleepSecond(wait_time);
        }

        return(true);
    }

    PreciseTime MIDIPlayer::GetPlayTime()
    {
        if(play_state.load()!=MIDIPlayState::Play)
            return 0;

        PreciseTime st;
        uint base;

        lock.Lock();

        st=start_time;
        base=audio_buffer_count;

        lock.Unlock();

        return GetTimeSec()-st+(base*wait_time);
    }

    void MIDIPlayer::SetFadeTime(PreciseTime fade_in,PreciseTime fade_out)
    {
        lock.Lock();

        fade_in_time=fade_in;
        fade_out_time=fade_out;

        lock.Unlock();
    }

    void MIDIPlayer::AutoGain(float target_gain,PreciseTime duration,const PreciseTime cur_time)
    {
        lock.Lock();

        gain_ramp.Start(cur_time,audiosource.GetGain(),target_gain,duration);

        lock.Unlock();
    }

    // ====================================================================
    // MIDI配置接口实现
    // ====================================================================

    bool MIDIPlayer::SetSoundFont(const char *path)
    {
        if(!midi_config)return false;
        if(!midi_config->SetSoundFont)return false;

        midi_config->SetSoundFont(path);
        current_soundfont = path ? path : "";
        return true;
    }

    bool MIDIPlayer::SetBank(int bank_id)
    {
        if(!midi_config)return false;
        if(!midi_config->SetBankID)return false;

        midi_config->SetBankID(bank_id);
        current_bank_id = bank_id;
        return true;
    }

    bool MIDIPlayer::SetBankFile(const char *path)
    {
        if(!midi_config)return false;
        if(!midi_config->SetSoundFont)return false;

        midi_config->SetSoundFont(path);
        current_soundfont = path ? path : "";
        current_bank_file = path ? path : "";
        return true;
    }

    bool MIDIPlayer::SetSampleRate(int sample_rate)
    {
        if(!midi_config)return false;
        if(!midi_config->SetSampleRate)return false;

        midi_config->SetSampleRate(sample_rate);
        current_sample_rate = sample_rate;
        return true;
    }

    const char* MIDIPlayer::GetSoundFont()const
    {
        if(!midi_config)return nullptr;
        if(!current_soundfont.IsEmpty())
            return current_soundfont.c_str();
        if(midi_config->GetDefaultBank)
            return midi_config->GetDefaultBank();
        return nullptr;
    }

    int MIDIPlayer::GetBank()const
    {
        return current_bank_id;
    }

    const char* MIDIPlayer::GetBankFile()const
    {
        if(!current_bank_file.IsEmpty())
            return current_bank_file.c_str();
        if(midi_config && midi_config->GetDefaultBank)
            return midi_config->GetDefaultBank();
        return nullptr;
    }

    int MIDIPlayer::GetSampleRate()const
    {
        return current_sample_rate;
    }

    // ====================================================================
    // MIDI通道控制接口实现
    // ====================================================================

    int MIDIPlayer::GetChannelCount()const
    {
        if(!midi_channels)return 0;
        if(!midi_channels->GetChannelCount)return 0;

        return midi_channels->GetChannelCount();
    }

    bool MIDIPlayer::GetChannelInfo(int channel, MIDIChannelInfo *info)const
    {
        if(!midi_channels)return false;
        if(!midi_channels->GetChannelInfo)return false;

        return midi_channels->GetChannelInfo(channel,info);
    }

    bool MIDIPlayer::SetChannelProgram(int channel, int program)
    {
        if(!midi_channels)return false;
        if(!midi_channels->SetChannelProgram)return false;

        midi_channels->SetChannelProgram(channel,program);
        return true;
    }

    bool MIDIPlayer::SetChannelVolume(int channel, int volume)
    {
        if(!midi_channels)return false;
        if(!midi_channels->SetChannelVolume)return false;

        midi_channels->SetChannelVolume(channel,(float)volume);
        return true;
    }

    bool MIDIPlayer::SetChannelPan(int channel, int pan)
    {
        if(!midi_channels)return false;
        if(!midi_channels->SetChannelPan)return false;

        midi_channels->SetChannelPan(channel,(float)pan);
        return true;
    }

    bool MIDIPlayer::SetChannelMute(int channel, bool mute)
    {
        if(!midi_channels)return false;
        if(!midi_channels->MuteChannel)return false;

        midi_channels->MuteChannel(channel,mute);
        return true;
    }

    bool MIDIPlayer::SetChannelSolo(int channel, bool solo)
    {
        if(!midi_channels)return false;
        if(!midi_channels->SoloChannel)return false;

        midi_channels->SoloChannel(channel,solo);
        return true;
    }

    bool MIDIPlayer::ResetChannel(int channel)
    {
        (void)channel;
        return false;
    }

    bool MIDIPlayer::ResetAllChannels()
    {
        return false;
    }

    bool MIDIPlayer::GetChannelActivity(int channel)const
    {
        MIDIChannelInfo info={0};
        if(!midi_channels)
            return false;
        if(!midi_channels->GetChannelInfo)
            return false;
        if(!midi_channels->GetChannelInfo(channel, &info))
            return false;
        return info.note_count > 0;
    }

    int MIDIPlayer::DecodeChannel(int channel, int16_t **buffer, int samples)
    {
        if(!midi_channels || !midi_channels->OpenMultiChannel || !midi_channels->ReadChannel || !midi_channels->CloseMultiChannel)
            return 0;
        if(!audio_data || audio_data_size <= 0 || !buffer || samples <= 0)
            return 0;

        if(!*buffer)
            *buffer = new int16_t[samples];

        double total_time=0;
        void* stream = midi_channels->OpenMultiChannel(audio_data, audio_data_size, &al_format, &sample_rate, &total_time);
        if(!stream)
            return 0;

        uint bytes_read = midi_channels->ReadChannel(stream, channel, reinterpret_cast<char*>(*buffer), (uint)(samples * sizeof(int16_t)));
        midi_channels->CloseMultiChannel(stream);
        return (int)(bytes_read / sizeof(int16_t));
    }

    int MIDIPlayer::DecodeAllChannels(int16_t **buffers, int samples)
    {
        if(!midi_channels || !midi_channels->OpenMultiChannel || !midi_channels->ReadChannels || !midi_channels->CloseMultiChannel)
            return 0;
        if(!audio_data || audio_data_size <= 0 || !buffers || samples <= 0)
            return 0;

        double total_time=0;
        void* stream = midi_channels->OpenMultiChannel(audio_data, audio_data_size, &al_format, &sample_rate, &total_time);
        if(!stream)
            return 0;

        int channel_count = 16;
        int channels[16];
        char* pcm_buffers[16];

        for(int i=0;i<channel_count;i++)
        {
            channels[i]=i;
            if(!buffers[i])
                buffers[i]=new int16_t[samples];
            pcm_buffers[i]=reinterpret_cast<char*>(buffers[i]);
        }

        uint bytes_read = midi_channels->ReadChannels(stream, channels, channel_count, pcm_buffers, (uint)(samples * sizeof(int16_t)));
        midi_channels->CloseMultiChannel(stream);
        return (int)(bytes_read / sizeof(int16_t));
    }

}//namespace hgl::audio
