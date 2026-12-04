// DemoConsole.h
// CN: 示例程序控制台输出垫片。
//    引擎规范禁止使用 STL 流（<iostream>、std::cout、std::cerr、std::endl），
//    本垫片用 AnsiString 累积一条语句的全部片段，在语句结束时通过 HGL 全局日志宏
//    （GLogInfo / GLogError）一次性输出，尽量保留示例原有的逐行打印观感。
// EN: Console shim used by the examples. It buffers a streamed message in an
//    AnsiString and flushes it once, through the HGL global logging macros.
#ifndef HGL_AUDIO_DEMO_CONSOLE_H
#define HGL_AUDIO_DEMO_CONSOLE_H

#include <string.h>

#include <hgl/log/Log.h>
#include <hgl/log/Logger.h>
#include <hgl/type/String.h>
#include <hgl/type/ValueArray.h>

namespace hgl
{
namespace audio
{
    /**
     * @brief CN: 独立示例的日志初始化。未初始化时 HGL 没有任何 outputter，
     *        GLogXxx 的输出会被直接丢弃，示例将看不到任何打印。
     *        InitLogger 会挂上控制台与文件两个 outputter，日志文件写入
     *        %LOCALAPPDATA%\.cmgdk\，不会污染示例的工作目录。
     *        EN: Bootstraps the HGL log outputters for standalone samples.
     */
    inline void DemoLoggerInit()
    {
        static const bool inited = []() -> bool
        {
            hgl::logger::InitLogger(OS_TEXT("CMAudio"));
            return true;
        }();
        (void)inited;
    }

    /** @brief CN: 换行标记（等价于旧代码里的 std::endl） EN: Line-break manipulator */
    struct DemoEndlT {};
    inline constexpr DemoEndlT DemoEndl{};

    /**
     * @brief CN: 单条输出语句的累积器，析构时写日志
     *        EN: Accumulates one output statement and writes it to the log when destroyed
     */
    class DemoStream
    {
    private:
        AnsiString text;
        bool error;

        DemoStream(const DemoStream&) = delete;
        DemoStream& operator=(const DemoStream&) = delete;

        void AppendText(const char* s) { if (s) text += AnsiString(s); }

    public:
        explicit DemoStream(bool inError) : error(inError) { DemoLoggerInit(); }
        ~DemoStream() { Flush(); }

        /** @brief CN: 立即输出已累积内容 EN: Emit the buffered text now */
        void Flush()
        {
            if (text.IsEmpty()) return;
            const char* s = text.c_str();
            // 日志宏自带 { }，必须用复合语句包裹，否则 if/else 会出现悬空 else
            if (error) { GLogError(u8"%s", s); }
            else { GLogInfo(u8"%s", s); }
            text = AnsiString();
        }

        DemoStream& operator<<(DemoEndlT) { text += AnsiString("\n"); return *this; }

        DemoStream& operator<<(const char* v) { AppendText(v); return *this; }
        DemoStream& operator<<(const AnsiString& v) { text += v; return *this; }
#ifdef HGL_SUPPORT_CHAR8_T
        DemoStream& operator<<(const U8String& v) { AppendText((const char*)v.c_str()); return *this; }
#endif
        DemoStream& operator<<(const OSString& v)
        {
            for (int i = 0; i < v.Length(); ++i)
            {
                uint c = (uint)v[i];
                text += AnsiString::charOf(c < 128u ? (char)c : '?');
            }
            return *this;
        }

        DemoStream& operator<<(bool v) { AppendText(v ? "true" : "false"); return *this; }
        DemoStream& operator<<(char v) { text += AnsiString::charOf(v); return *this; }
        DemoStream& operator<<(signed char v) { text += AnsiString::numberOf((int)v); return *this; }
        DemoStream& operator<<(unsigned char v) { text += AnsiString::numberOf((uint)v); return *this; }
        DemoStream& operator<<(wchar_t v) { text += AnsiString::charOf((wchar_t)v < 128 ? (char)v : '?'); return *this; }
        DemoStream& operator<<(short v) { text += AnsiString::numberOf((int)v); return *this; }
        DemoStream& operator<<(unsigned short v) { text += AnsiString::numberOf((uint)v); return *this; }
        DemoStream& operator<<(int v) { text += AnsiString::numberOf(v); return *this; }
        DemoStream& operator<<(unsigned int v) { text += AnsiString::numberOf(v); return *this; }
        DemoStream& operator<<(long v) { text += AnsiString::numberOf((int64)v); return *this; }
        DemoStream& operator<<(unsigned long v) { text += AnsiString::numberOf((uint64)v); return *this; }
        DemoStream& operator<<(long long v) { text += AnsiString::numberOf((int64)v); return *this; }
        DemoStream& operator<<(unsigned long long v) { text += AnsiString::numberOf((uint64)v); return *this; }
        DemoStream& operator<<(float v) { text += AnsiString::floatOf(v, 6); return *this; }
        DemoStream& operator<<(double v) { text += AnsiString::floatOf(v, 6); return *this; }

        /** @brief CN: 指针按十六进制输出 EN: Pointers print as hexadecimal */
        template<typename T> DemoStream& operator<<(T* p)
        {
            text += PointerToHexString<char>((const void*)p);
            return *this;
        }

        /** @brief CN: 兼容其它 HGL 字符串类型 EN: Accept the other HGL string specializations */
        template<typename T> DemoStream& operator<<(const String<T>& v)
        {
            AppendText((const char*)v.c_str());
            return *this;
        }
    };

    /** @brief CN: 标准输出等价物 EN: stdout-equivalent demo stream */
    inline DemoStream DemoOut() { return DemoStream(false); }
    /** @brief CN: 标准错误等价物 EN: stderr-equivalent demo stream */
    inline DemoStream DemoErr() { return DemoStream(true); }

    /** @brief CN: 十六进制文本（替代 std::hex / std::dec） EN: Lower-case hex text
     *  注：CMCore 的 String::hexOf 模板体与 hgl::htos 签名不匹配（5 参调 4 参），
     *      一旦被实例化即编译失败，故这里直接使用 htos_lower。 */
    inline AnsiString DemoHex(uint value)
    {
        char buf[2 * sizeof(uint) + 2];
        hgl::htos_lower<char, uint>(buf, (int)sizeof(buf), value);
        return AnsiString(buf);
    }
    inline AnsiString DemoHex(uint64 value)
    {
        char buf[2 * sizeof(uint64) + 2];
        hgl::htos_lower<char, uint64>(buf, (int)sizeof(buf), value);
        return AnsiString(buf);
    }

    /**
     * @brief CN: 调整 ValueArray 长度并清零新元素（std::vector::resize 语义）
     *        EN: Resize a ValueArray and zero-fill it like std::vector::resize
     */
    template<typename T, typename C> void ResizeZero(ValueArray<T>& array, C count)
    {
        int n = (int)count;
        if (n < 0) n = 0;
        array.Resize(n);
        if (n > 0) memset(array.GetData(), 0, sizeof(T) * (size_t)n);
    }

    /**
     * @brief CN: 值阵列逐字节比较（std::vector 的 operator== 语义）
     *        EN: Bitwise compare two trivially-copyable ValueArray like std::vector::operator==
     */
    template<typename T> bool DemoArrayEqual(const ValueArray<T>& a, const ValueArray<T>& b)
    {
        const int n = a.GetCount();
        if (n != b.GetCount()) return false;
        if (n == 0) return true;
        return memcmp(a.GetData(), b.GetData(), sizeof(T) * (size_t)n) == 0;
    }

    /**
     * @brief CN: 调整长度并全部填充（std::vector::resize(n, v) 语义）
     *        EN: Resize and fill every element like std::vector::resize(n, v)
     */
    template<typename T, typename C> void ResizeFill(ValueArray<T>& array, C count, const T& value)
    {
        int n = (int)count;
        if (n < 0) n = 0;
        array.Resize(n);
        for (int i = 0; i < n; ++i) array[i] = value;
    }
}
}

#endif // HGL_AUDIO_DEMO_CONSOLE_H
