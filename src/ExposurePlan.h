#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace hdr {

enum class RefRole { Brightest, Average, Darkest };
enum class ShotOrder { DarkToBright, BrightToDark };
enum class IsoPolicy { Fixed, Compensate, PreferLowIso, Explicit };
// ManualTv: camera in M, Tv set by SDK. BulbOnly: camera in Bulb, exposure timed by the PC.
enum class Strategy { ManualTv, BulbOnly };

struct PlanInput {
    Strategy strategy = Strategy::BulbOnly;
    RefRole role = RefRole::Average;
    double refSeconds = 1.0;
    double refIso = 100.0;
    int shots = 5;
    double evStep = 2.0;
    ShotOrder order = ShotOrder::DarkToBright;
    IsoPolicy isoPolicy = IsoPolicy::Compensate;
    double isoMin = 0;        // 0 = lowest settable
    double isoMax = 0;        // 0 = highest settable
    double tMax = 0;          // 0 = no cap (beyond what the strategy allows)
    double minBulbSeconds = 1.0;
    std::vector<std::uint32_t> settableTv;  // empty = full table
    std::vector<std::uint32_t> settableIso; // empty = full table
    std::vector<std::pair<double, double>> explicitShots; // (seconds, ISO)
};

struct PlannedShot {
    double targetEv = 0;      // stops relative to the reference, + = brighter
    double seconds = 0;
    std::uint32_t tvCode = 0; // ManualTv only
    std::uint32_t isoCode = 0;
    double iso = 0;
    double evError = 0;       // actual - target, stops
};

struct Plan {
    std::vector<PlannedShot> shots;
    std::vector<std::string> warnings;
    std::string error;
    double tMin = 0;
    double tMax = 0;
    bool ok() const { return error.empty(); }
    double totalExposureSeconds() const;
};

Plan buildPlan(const PlanInput& in);

const char* toString(RefRole v);
const char* toString(ShotOrder v);
const char* toString(IsoPolicy v);
const char* toString(Strategy v);

} // namespace hdr
