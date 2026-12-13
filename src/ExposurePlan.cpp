#include "ExposurePlan.h"

#include "PropertyTables.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <sstream>

namespace hdr {
namespace {

// Relative tolerance absorbing nominal-vs-APEX differences (~0.03 EV).
constexpr double kTol = 0.02;
constexpr double kNoCap = 1e9;

struct Opt {
    std::uint32_t code;
    double value;
};

template <typename Fn>
std::vector<Opt> buildOpts(const std::vector<std::uint32_t>& codes, Fn valueOf) {
    std::vector<Opt> out;
    for (auto c : codes) {
        if (auto v = valueOf(c)) out.push_back({c, *v});
    }
    std::sort(out.begin(), out.end(), [](const Opt& a, const Opt& b) { return a.value < b.value; });
    out.erase(std::unique(out.begin(), out.end(),
                          [](const Opt& a, const Opt& b) { return std::fabs(a.value - b.value) < 1e-9; }),
              out.end());
    return out;
}

std::optional<Opt> nearest(const std::vector<Opt>& opts, double value) {
    std::optional<Opt> best;
    double bestDist = 1e300;
    for (const auto& o : opts) {
        double d = std::fabs(std::log2(o.value / value));
        if (d < bestDist - 1e-9) {
            bestDist = d;
            best = o;
        }
    }
    return best;
}

std::optional<Opt> smallestAtLeast(const std::vector<Opt>& opts, double value) {
    for (const auto& o : opts) {
        if (o.value >= value * (1 - kTol)) return o;
    }
    return std::nullopt;
}

std::optional<Opt> largestAtMost(const std::vector<Opt>& opts, double value) {
    for (auto it = opts.rbegin(); it != opts.rend(); ++it) {
        if (it->value <= value * (1 + kTol)) return *it;
    }
    return std::nullopt;
}

std::string describe(double seconds, double iso) {
    return formatSeconds(seconds) + " @ ISO " + formatIso(iso);
}

} // namespace

double Plan::totalExposureSeconds() const {
    double sum = 0;
    for (const auto& s : shots) sum += s.seconds;
    return sum;
}

Plan buildPlan(const PlanInput& in) {
    Plan plan;
    auto fail = [&plan](const std::string& msg) {
        plan.error = msg;
        plan.shots.clear();
        return plan;
    };

    const bool manual = in.strategy == Strategy::ManualTv;
    const bool isExplicit = in.isoPolicy == IsoPolicy::Explicit;

    if (!isExplicit) {
        if (in.shots < 1 || in.shots > 99) return fail("Number of shots must be between 1 and 99.");
        if (in.shots > 1 && !(in.evStep > 0 && in.evStep <= 6)) return fail("EV step must be > 0 and <= 6.");
        if (!(in.refSeconds > 0)) return fail("Reference exposure time must be > 0.");
        if (!(in.refIso > 0)) return fail("Reference ISO must be a fixed value (ISO Auto is not supported).");
    } else if (in.explicitShots.empty()) {
        return fail("ISO policy 'explicit' requires a list of shots (seconds@ISO).");
    }

    const auto tvOpts = buildOpts(in.settableTv.empty() ? allTvCodes() : in.settableTv, tvSeconds);
    const auto isoAll = buildOpts(in.settableIso.empty() ? allIsoCodes() : in.settableIso, isoValue);
    if (isoAll.empty()) return fail("Camera reports no settable ISO values.");

    std::vector<Opt> isoRange;
    for (const auto& o : isoAll) {
        if (in.isoMin > 0 && o.value < in.isoMin * (1 - kTol)) continue;
        if (in.isoMax > 0 && o.value > in.isoMax * (1 + kTol)) continue;
        isoRange.push_back(o);
    }
    if (isoRange.empty()) return fail("No settable ISO value lies within the configured ISO range.");

    if (manual) {
        if (tvOpts.empty()) return fail("Camera reports no settable shutter speeds (is it in Bulb mode?).");
        plan.tMin = tvOpts.front().value;
        plan.tMax = tvOpts.back().value;
        if (in.tMax > 0) plan.tMax = std::min(plan.tMax, in.tMax);
    } else {
        if (!(in.minBulbSeconds > 0)) return fail("Minimum bulb time must be > 0.");
        plan.tMin = in.minBulbSeconds;
        plan.tMax = in.tMax > 0 ? in.tMax : kNoCap;
    }
    if (plan.tMax < plan.tMin) return fail("Maximum exposure time is below the minimum exposure time.");

    std::vector<Opt> tvUsable;
    for (const auto& o : tvOpts) {
        if (o.value <= plan.tMax * (1 + kTol)) tvUsable.push_back(o);
    }

    auto outOfRangeHint = [&](double t) -> std::string {
        std::ostringstream os;
        if (t > plan.tMax) {
            if (manual && (in.tMax <= 0 || in.tMax >= tvOpts.back().value)) {
                os << "Exposures longer than " << formatSeconds(tvOpts.back().value)
                   << " need Bulb: set the camera to B (or Tv=BULB in M) and re-read it.";
            } else {
                os << "Exceeds the maximum exposure time " << formatSeconds(plan.tMax) << ".";
            }
            if (in.isoPolicy == IsoPolicy::Fixed) os << " Or use ISO policy compensate/prefer-low-iso.";
        } else {
            os << "Below the minimum exposure time " << formatSeconds(plan.tMin) << ".";
            if (in.isoPolicy == IsoPolicy::Fixed) os << " Use ISO policy compensate, or";
            os << " raise the reference ISO for headroom, reduce shots/EV step";
            if (!manual) os << ", or lower min_bulb_s";
            os << ".";
        }
        return os.str();
    };

    // Returns false (and sets plan.error) if t cannot be realized.
    auto realize = [&](double t, double iso, PlannedShot& shot) -> bool {
        if (t > plan.tMax * (1 + kTol) || t < plan.tMin * (1 - kTol)) {
            plan.error = "Shot needs " + describe(t, iso) + ". " + outOfRangeHint(t);
            return false;
        }
        if (manual) {
            auto tv = nearest(tvUsable, t);
            if (!tv) {
                plan.error = "No settable shutter speed for " + formatSeconds(t) + ".";
                return false;
            }
            shot.tvCode = tv->code;
            shot.seconds = tv->value;
        } else {
            shot.seconds = std::clamp(t, plan.tMin, plan.tMax);
        }
        return true;
    };

    const double refProduct = in.refSeconds * in.refIso;

    if (isExplicit) {
        for (const auto& [t, iso] : in.explicitShots) {
            if (!(t > 0) || !(iso > 0)) return fail("Explicit shots need positive time and ISO.");
            auto isoOpt = nearest(isoAll, iso);
            PlannedShot shot;
            shot.isoCode = isoOpt->code;
            shot.iso = isoOpt->value;
            if (!realize(t, iso, shot)) return fail(plan.error);
            shot.targetEv = refProduct > 0 ? std::log2(t * iso / refProduct) : 0;
            shot.evError = std::log2(shot.seconds * shot.iso / (t * iso));
            plan.shots.push_back(shot);
        }
    } else {
        std::vector<double> offsets;
        for (int i = 0; i < in.shots; ++i) {
            switch (in.role) {
            case RefRole::Brightest: offsets.push_back(-i * in.evStep); break;
            case RefRole::Darkest: offsets.push_back(i * in.evStep); break;
            case RefRole::Average: offsets.push_back((i - (in.shots - 1) / 2.0) * in.evStep); break;
            }
        }
        std::sort(offsets.begin(), offsets.end());

        const Opt isoRef = *nearest(isoAll, in.refIso);
        for (double k : offsets) {
            const double product = refProduct * std::pow(2.0, k);
            Opt iso = isoRef;
            if (in.isoPolicy == IsoPolicy::Compensate || in.isoPolicy == IsoPolicy::PreferLowIso) {
                if (in.isoPolicy == IsoPolicy::PreferLowIso) iso = isoRange.front();
                const double t = product / iso.value;
                if (t > plan.tMax * (1 + kTol)) {
                    auto up = smallestAtLeast(isoRange, product / plan.tMax);
                    if (!up) {
                        char ev[32];
                        std::snprintf(ev, sizeof(ev), "%+.2f", k);
                        return fail(std::string("Shot at ") + ev + " EV needs ISO above " +
                                    formatIso(isoRange.back().value) + " at " + formatSeconds(plan.tMax) +
                                    ". Raise iso_max or t_max, or reduce the EV range.");
                    }
                    iso = *up;
                } else if (t < plan.tMin * (1 - kTol)) {
                    auto down = in.isoPolicy == IsoPolicy::Compensate ? largestAtMost(isoRange, product / plan.tMin)
                                                                      : std::nullopt;
                    if (!down) {
                        return fail("Shot needs " + describe(t, iso.value) + " but lowest usable ISO is " +
                                    formatIso(isoRange.front().value) + ". " + outOfRangeHint(t));
                    }
                    iso = *down;
                }
            }
            PlannedShot shot;
            shot.targetEv = k;
            shot.isoCode = iso.code;
            shot.iso = iso.value;
            if (!realize(product / iso.value, iso.value, shot)) return fail(plan.error);
            shot.evError = std::log2(shot.seconds * shot.iso / product);
            plan.shots.push_back(shot);
        }
        if (in.order == ShotOrder::BrightToDark) std::reverse(plan.shots.begin(), plan.shots.end());
    }

    for (std::size_t i = 0; i < plan.shots.size(); ++i) {
        const auto& s = plan.shots[i];
        if (!manual && s.seconds < 1.0) {
            plan.warnings.push_back("Shot " + std::to_string(i + 1) + ": bulb " + formatSeconds(s.seconds) +
                                    " is short; PC timing jitter (tens of ms) makes it less accurate.");
        }
        if (std::fabs(s.evError) > 1.0 / 6) {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%+.2f", s.evError);
            plan.warnings.push_back("Shot " + std::to_string(i + 1) + ": exposure deviates " + buf +
                                    " EV from target (nearest settable value).");
        }
    }
    return plan;
}

const char* toString(RefRole v) {
    switch (v) {
    case RefRole::Brightest: return "brightest";
    case RefRole::Average: return "average";
    case RefRole::Darkest: return "darkest";
    }
    return "?";
}

const char* toString(ShotOrder v) {
    return v == ShotOrder::DarkToBright ? "dark-to-bright" : "bright-to-dark";
}

const char* toString(IsoPolicy v) {
    switch (v) {
    case IsoPolicy::Fixed: return "fixed";
    case IsoPolicy::Compensate: return "compensate";
    case IsoPolicy::PreferLowIso: return "prefer-low-iso";
    case IsoPolicy::Explicit: return "explicit";
    }
    return "?";
}

const char* toString(Strategy v) {
    return v == Strategy::ManualTv ? "manual" : "bulb";
}

} // namespace hdr
