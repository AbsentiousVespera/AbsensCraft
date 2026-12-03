#pragma once

namespace absenscraft::sanity
{
    enum class Stage { Steady, Uneasy, Frayed, Broken };

    struct Environment
    {
        bool inRealm = false;
        double drainPerMinute = 0.0;
        int blockLight = 15;
    };

    inline constexpr double Maximum = 100.0;
    inline constexpr int SafeLight = 12;
    inline constexpr int DarkLight = 4;
    inline constexpr double DarknessDrainPerSecond = 0.10;
    inline constexpr double LightRecoveryPerSecond = 0.20;
    inline constexpr double OutsideRecoveryPerSecond = 0.10;
    inline constexpr double DamageLoss = 1.5;

    double Clamp(double value);
    Stage GetStage(double value);
    double DeltaPerSecond(Environment environment);
    double Step(double current, Environment environment, int seconds);
    double Lose(double current, double amount);
    double Restore(double current, double amount);
}
