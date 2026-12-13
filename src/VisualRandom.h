#ifndef KYS_SRC_VISUAL_RANDOM_H
#define KYS_SRC_VISUAL_RANDOM_H

#include <random>

// Non-deterministic PRNG for visual/ambient effects only (never gameplay simulation).
class VisualRandom
{
public:
    VisualRandom()
    {
        set_seed();
    }

    void set_seed()
    {
        std::random_device device;
        generator_.seed(device());
        uniformDist_.reset();
    }

    void set_seed(unsigned int seed)
    {
        generator_.seed(seed);
        uniformDist_.reset();
    }

    void set_parameter(double a, double b)
    {
        uniformDist_.param(std::uniform_real_distribution<double>::param_type(a, b));
    }

    double rand()
    {
        return uniformDist_(generator_);
    }

    int rand_int(int n)
    {
        return static_cast<int>(rand() * n);
    }

    int rand_int(int low, int high)
    {
        return low + static_cast<int>(rand() * (high - low));
    }

private:
    std::mt19937 generator_;
    std::uniform_real_distribution<double> uniformDist_{ 0.0, 1.0 };
};

#endif // KYS_SRC_VISUAL_RANDOM_H
