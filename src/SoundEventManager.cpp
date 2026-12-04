#include<hgl/audio/SoundEventManager.h>
#include<hgl/audio/AudioEvent.h>
#include<hgl/utf.h>
#include<hgl/type/String.h>
#include<hgl/type/ValueArray.h>
#include<hgl/io/FileInputStream.h>


namespace hgl::audio
{
    namespace
    {
        // OSString(u16) → FNV1a 哈希（与 CueNameHash(UTF-8) 一致：先转 UTF-8 再哈希）
        uint32 HashEventKey(const OSString &s)
        {
            const U8String u=ToU8String(s);

            return CueNameHash(reinterpret_cast<const char *>(u.c_str()));
        }
    }

    // ====================================================================
    // 简单 TOML 解析辅助（section + key-value + 字符串数组）
    // 风格与 examples/AudioMixerSceneConfig.h 一致，避免引入重型 TOML 库
    // ====================================================================
    namespace
    {
        AnsiString Trim(const AnsiString &str)
        {
            return str.Trim();
        }

        AnsiString Unquote(const AnsiString &str)
        {
            const AnsiString s=Trim(str);
            const int len=s.Length();

            if(len>=2&&s[0]=='\"'&&s[len-1]=='\"')
                return s.SubString(1,len-2);

            return s;
        }

        float ParseFloat(const AnsiString &value)
        {
            float result=0.0f;
            Trim(value).ToFloat(result);
            return result;
        }

        bool ParseBool(const AnsiString &value)
        {
            const AnsiString v=Trim(value);
            return v=="true"||v=="1"||v=="yes"||v=="on";
        }

        // 解析字符串数组 ["a.wav", "b.wav"] -> 追加到 out
        void ParseStringArray(const AnsiString &value,OSStringList &out)
        {
            AnsiString s=Trim(value);
            const int len=s.Length();

            if(len>=2&&s[0]=='['&&s[len-1]==']')
                s=s.SubString(1,len-2);

            int start=0;

            while(start<=s.Length())
            {
                const int off=s.FindChar(start,',');
                const int end=(off<0)?s.Length():(start+off);
                const AnsiString u=Unquote(s.SubString(start,end-start));

                if(!u.IsEmpty())
                    out.Add(ToOSString(u.c_str()));

                start=end+1;
            }
        }
    }//namespace

    SoundEventManager::SoundEventManager()
    {
    }

    SoundEventManager::~SoundEventManager()
    {
        Clear();
    }

    bool SoundEventManager::AddEvent(const os_char *name,const SoundEventConfig &config)
    {
        if(!name||!(*name))return false;

        events[OSString(name)]=config;      // 覆盖语义

        return true;
    }

    bool SoundEventManager::RemoveEvent(const os_char *name)
    {
        if(!name||!(*name))return false;

        return events.DeleteByKey(OSString(name));
    }

    const SoundEventConfig *SoundEventManager::GetEvent(const os_char *name)const
    {
        if(!name||!(*name))return nullptr;

        return events.GetValuePointer(OSString(name));
    }

    const SoundEventConfig *SoundEventManager::GetEventByHash(uint32 hash)const
    {
        if(!hash)return nullptr;

        // 遍历事件表找哈希匹配（事件数通常几十，线性可接受）
        const SoundEventConfig *result=nullptr;

        events.EnumKeys([&](const OSString &key)
        {
            if(HashEventKey(key)==hash)
                result=events.GetValuePointer(key);
        });

        return result;
    }

    bool SoundEventManager::Contains(const os_char *name)const
    {
        if(!name||!(*name))return false;

        return events.ContainsKey(OSString(name));
    }

    int SoundEventManager::GetCount()const
    {
        return events.GetCount();
    }

    void SoundEventManager::Clear()
    {
        events.Clear();
        snapshots.Clear();
    }

    // ---- 混音快照（T2）----

    bool SoundEventManager::AddSnapshot(const os_char *name,const SnapshotConfig &config)
    {
        if(!name||!(*name))return false;

        snapshots[OSString(name)]=config;

        return true;
    }

    bool SoundEventManager::RemoveSnapshot(const os_char *name)
    {
        if(!name||!(*name))return false;

        return snapshots.DeleteByKey(OSString(name));
    }

    const SnapshotConfig *SoundEventManager::GetSnapshot(const os_char *name)const
    {
        if(!name||!(*name))return nullptr;

        return snapshots.GetValuePointer(OSString(name));
    }

    const SnapshotConfig *SoundEventManager::GetSnapshotByHash(uint32 hash)const
    {
        if(!hash)return nullptr;

        const SnapshotConfig *result=nullptr;

        snapshots.EnumKeys([&](const OSString &key)
        {
            if(HashEventKey(key)==hash)
                result=snapshots.GetValuePointer(key);
        });

        return result;
    }

    bool SoundEventManager::ContainsSnapshot(const os_char *name)const
    {
        if(!name||!(*name))return false;

        return snapshots.ContainsKey(OSString(name));
    }

    int SoundEventManager::GetSnapshotCount()const
    {
        return snapshots.GetCount();
    }

    bool SoundEventManager::LoadFromTOML(const char *filename)
    {
        if(!filename||!(*filename))return false;

        io::OpenFileInputStream fis(ToOSString(filename));
        if(!fis)return false;

        const int64 file_size=fis->GetSize();
        if(file_size<=0)return false;

        hgl::ValueArray<char> raw;
        raw.Resize((int)file_size+1);

        const int64 read_bytes=fis->Read(raw.GetData(),file_size);
        if(read_bytes<=0)return false;

        const char *text=raw.GetData();
        const int total=(int)read_bytes;

        // 跳过 UTF-8 BOM
        int line_pos=(total>=3&&(unsigned char)text[0]==0xEF&&(unsigned char)text[1]==0xBB
                      &&(unsigned char)text[2]==0xBF)?3:0;

        AnsiString line;
        AnsiString current_event;
        AnsiString current_snapshot;
        SoundEventConfig current_config;
        SnapshotConfig current_snapshot_config;
        bool in_event=false;
        bool in_snapshot=false;
        bool in_snapshot_gain=false;
        bool in_rtpc=false;
        RTPCConfig current_rtpc;

        int loaded=0;

        while(line_pos<=total)
        {
            int nl=-1;
            for(int i=line_pos;i<total;i++){if(text[i]=='\n'){nl=i;break;}}

            line=AnsiString(text+line_pos,((nl<0)?total:nl)-line_pos);
            line_pos=(nl<0)?(total+1):(nl+1);

            line=line.Trim();

            if(line.IsEmpty()||line[0]=='#')continue;

            // 段头：[[数组表]] 或 [表]
            if(line[0]=='[')
            {
                const bool is_array=(line.Length()>=2&&line[1]=='[');
                AnsiString section;

                if(is_array)
                    section=line.SubString(2,line.Length()-4);     // 去掉 [[ ]]
                else
                    section=line.SubString(1,line.Length()-2);     // 去掉 [ ]

                // RTPC 数组表 [[event.xxx.rtpc]]：属于当前事件，不退出事件上下文
                if(is_array&&section.StartsWith("event.")&&section.FindString(AnsiString(".rtpc"))>=0&&in_event)
                {
                    // 保存上一个 rtpc（若已有）
                    if(!current_rtpc.param.IsEmpty())
                        current_config.rtpc.Add(current_rtpc);

                    current_rtpc=RTPCConfig();
                    in_rtpc=true;
                    continue;
                }

                // 普通段头：保存上一个事件
                if(in_event&&!current_event.IsEmpty())
                {
                    // flush 当前 rtpc
                    if(in_rtpc&&!current_rtpc.param.IsEmpty())
                        current_config.rtpc.Add(current_rtpc);

                    AddEvent(ToOSString(current_event.c_str()).c_str(),current_config);
                    ++loaded;
                }

                // 快照 bus_gain 子段：不保存上一个快照（续写当前快照）
                const AnsiString gain_scope=(section.Length()>=19)?section.SubString(10,section.Length()-19)
                                                                  :section.SubString(10);

                const bool is_bus_gain_sub=(!is_array&&section.StartsWith("snapshots.")
                                            &&section.FindString(AnsiString(".bus_gain"))>=0
                                            &&!current_snapshot.IsEmpty()
                                            &&gain_scope==current_snapshot);

                // 保存上一个快照（bus_gain 子段除外）
                if(!is_bus_gain_sub&&in_snapshot&&!current_snapshot.IsEmpty())
                {
                    AddSnapshot(ToOSString(current_snapshot.c_str()).c_str(),current_snapshot_config);
                    ++loaded;
                }

                in_event=false;
                in_snapshot=false;
                in_snapshot_gain=false;
                in_rtpc=false;

                // 事件段 [event.xxx]
                if(section.StartsWith("event."))
                {
                    current_event=section.SubString(6);
                    current_config=SoundEventConfig();
                    in_event=true;
                }
                // 快照段 [snapshots.xxx] 或 [snapshots.xxx.bus_gain]
                else if(section.StartsWith("snapshots."))
                {
                    AnsiString sub=section.SubString(10);     // 去掉 "snapshots."

                    const bool is_bus_gain=(sub.Length()>=9&&sub.EndsWith(".bus_gain"));

                    if(is_bus_gain)     // 以 .bus_gain 结尾
                    {
                        current_snapshot=sub.SubString(0,sub.Length()-9);
                        in_snapshot=true;
                        in_snapshot_gain=true;
                    }
                    else
                    {
                        current_snapshot=sub;
                        current_snapshot_config=SnapshotConfig();
                        in_snapshot=true;
                    }
                }

                continue;
            }

            const int eq=line.FindChar('=');
            if(eq<0)continue;

            const AnsiString key=line.SubString(0,eq).Trim();
            const AnsiString value=line.SubString(eq+1).Trim();

            // 快照总线增益行：Music = -6.0
            if(in_snapshot_gain)
            {
                current_snapshot_config.SetGain(AudioBusTypeFromString(key.c_str()),ParseFloat(value));
                continue;
            }

            // RTPC 字段
            if(in_rtpc)
            {
                if     (key=="param")     current_rtpc.param=ToOSString(Unquote(value).c_str());
                else if(key=="min")       current_rtpc.min=ParseFloat(value);
                else if(key=="max")       current_rtpc.max=ParseFloat(value);
                else if(key=="target")    current_rtpc.target=RTPCTargetFromString(Unquote(value).c_str());
                else if(key=="min_value") current_rtpc.min_value=ParseFloat(value);
                else if(key=="max_value") current_rtpc.max_value=ParseFloat(value);

                continue;
            }

            if(!in_event)continue;

            if     (key=="file")            current_config.files.Add(ToOSString(Unquote(value).c_str()));
            else if(key=="files")           ParseStringArray(value,current_config.files);
            else if(key=="sequence")        ParseStringArray(value,current_config.sequence);
            else if(key=="children")        ParseStringArray(value,current_config.children);
            else if(key=="min_gain")        current_config.min_gain=ParseFloat(value);
            else if(key=="max_gain")        current_config.max_gain=ParseFloat(value);
            else if(key=="min_pitch")       current_config.min_pitch=ParseFloat(value);
            else if(key=="max_pitch")       current_config.max_pitch=ParseFloat(value);
            else if(key=="priority")        current_config.priority=ParseFloat(value);
            else if(key=="reference_distance") current_config.reference_distance=ParseFloat(value);
            else if(key=="max_distance")    current_config.max_distance=ParseFloat(value);
            else if(key=="rolloff_factor")  current_config.rolloff_factor=ParseFloat(value);
            else if(key=="loop")            current_config.loop=ParseBool(value);
            else if(key=="bus")             current_config.bus_type=AudioBusTypeFromString(Unquote(value).c_str());
        }

        // 保存最后一个事件
        if(in_event&&!current_event.IsEmpty())
        {
            // flush 当前 rtpc
            if(in_rtpc&&!current_rtpc.param.IsEmpty())
                current_config.rtpc.Add(current_rtpc);

            AddEvent(ToOSString(current_event.c_str()).c_str(),current_config);
            ++loaded;
        }

        // 保存最后一个快照
        if(in_snapshot&&!current_snapshot.IsEmpty())
        {
            AddSnapshot(ToOSString(current_snapshot.c_str()).c_str(),current_snapshot_config);
            ++loaded;
        }

        return loaded>0;
    }
}//namespace hgl::audio
