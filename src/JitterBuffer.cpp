#include<hgl/audio/JitterBuffer.h>
#include<cstring>

namespace hgl::audio
{
    JitterBuffer::JitterBuffer()
    {
        next_seq=0;
        max_buffered=5;
        started=false;
    }

    void JitterBuffer::Reset(uint32 start_seq)
    {
        buf.Clear();
        next_seq=start_seq;
        started=false;
    }

    bool JitterBuffer::Push(uint32 seq,const char *data,int size)
    {
        if(!data||size<=0)
            return(false);

        if(started)
        {
            if(seq<next_seq)            // 迟到包（已过播放时钟）
                return(false);
        }
        else
        {
            next_seq=seq;               // 首包：播放时钟从此开始
            started=true;
        }

        // 缓冲上限：丢弃最旧（防极端延迟下缓冲无限增长）
        while((uint)buf.GetCount()>=max_buffered)
            buf.DeleteAt(0);

        Entry e;
        e.data.Add(data,size);
        buf.AddOrUpdate(seq,e);

        return(true);
    }

    int JitterBuffer::Poll(char *out,int out_cap)
    {
        if(!out||out_cap<=0)
            return(0);

        Entry *e=buf.GetValuePointer(next_seq);

        if(e)
        {
            const int n=e->data.GetCount();

            if(n<=out_cap)
                memcpy(out,e->data.GetData(),n);

            buf.DeleteByKey(next_seq);
            next_seq++;
            return(n);
        }

        // 无帧：丢包或尚未到达。播放时钟照常推进（调用方走 PLC 隐藏）
        next_seq++;
        return(0);
    }
}//namespace hgl::audio
