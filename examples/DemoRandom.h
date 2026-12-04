// DemoRandom.h
// CN: 示例程序用的确定性随机源，替代 STL 的 <random>（std::mt19937 /
//    std::uniform_real_distribution）。使用 xorshift32，同种子同序列，保证示例回归可复现。
// EN: Deterministic xorshift32 generator used by the examples in place of <random>.
#ifndef HGL_AUDIO_DEMO_RANDOM_H
#define HGL_AUDIO_DEMO_RANDOM_H

#include <hgl/CoreType.h>

namespace hgl
{
namespace audio
{
    /** @brief CN: xorshift32 伪随机数发生器 EN: xorshift32 PRNG */
    class DemoRandom
    {
    private:
        uint32 state;

    public:
        explicit DemoRandom(uint32 seed = 1u) { SetSeed(seed); }

        void SetSeed(uint32 seed) { state = seed != 0u ? seed : 0x9E3779B9u; }

        uint32 Next()
        {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            return state;
        }

        /** @brief CN: [0,1) 区间浮点数 EN: Float in [0,1) */
        float NextFloat01() { return (float)((double)Next() / 4294967296.0); }
    };

    /** @brief CN: 均匀分布浮点采样器 EN: Uniform float distribution */
    class DemoUniform
    {
    private:
        float low;
        float high;

    public:
        DemoUniform(float inLow, float inHigh) : low(inLow), high(inHigh) {}

        float operator()(DemoRandom& random) { return low + (high - low) * random.NextFloat01(); }
    };
}
}

#endif // HGL_AUDIO_DEMO_RANDOM_H
