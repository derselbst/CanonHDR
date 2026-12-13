#include "Console.h"

#include "PropertyTables.h"
#include "Sdk.h"
#include "Shutdown.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <optional>

namespace hdr::console {
namespace {

std::string num(double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.6g", v);
    return buf;
}

std::string trim(const std::string& s) {
    std::size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string pad(std::string s, std::size_t width) {
    if (s.size() < width) s.append(width - s.size(), ' ');
    return s;
}

std::optional<Strategy> detectStrategy(const Camera& cam) {
    if (cam.tv == kTvBulb || cam.aeMode == kEdsAEMode_Bulb) return Strategy::BulbOnly;
    if (cam.aeMode == kEdsAEMode_Manual) return Strategy::ManualTv;
    return std::nullopt;
}

std::string noiseReductionLabel(EdsUInt32 v) {
    switch (v) {
    case 0: return "Off";
    case 1: return "On 1";
    case 2: return "On 2";
    case 3: return "On";
    case 4: return "Auto";
    default: return "value " + std::to_string(v);
    }
}

void printCameraStatus(const Camera& cam) {
    const auto iq = decodeImageQuality(cam.imageQuality);
    std::cout << "\n=== " << cam.label() << " ===\n";
    std::cout << "  Mode:            " << aeModeLabel(cam.aeMode) << "\n";
    std::cout << "  Shutter:         " << tvLabel(cam.tv) << "\n";
    std::cout << "  Aperture:        " << avLabel(cam.av) << "\n";
    std::cout << "  ISO:             " << isoLabel(cam.iso) << "\n";
    std::cout << "  Image quality:   " << iq.description << "\n";
    std::cout << "  Drive mode:      " << driveModeLabel(cam.driveMode) << "\n";
    std::cout << "  Shots left:      " << (cam.availableShots == kUnknown ? std::string("n/a") : std::to_string(cam.availableShots)) << "\n";
    std::cout << "  Battery:         " << batteryLabel(cam.battery) << "\n";
    if (cam.tempSupported) std::cout << "  Temperature:     " << tempStatusLabel(cam.tempStatus) << "\n";
    std::cout << "  Mirror lock-up:  "
              << (cam.mluSupported ? std::string("controllable via SDK (currently ") + (cam.mluSetting ? "on" : "off") + ")"
                                   : std::string("not controllable via SDK"))
              << "\n";
    if (cam.noiseReduction) {
        std::cout << "  Noise reduction: " << noiseReductionLabel(*cam.noiseReduction) << " (property 0x411, informational)\n";
    }
}

void printPlan(const CameraJob& job) {
    const auto& cfg = job.config;
    const auto& plan = job.plan;
    std::cout << "\nPlan for " << job.camera->label() << ":\n";
    std::cout << "  Control: " << (job.strategy == Strategy::ManualTv ? "shutter speed set via SDK (M mode)" : "PC-timed bulb")
              << ", aperture " << avLabel(job.camera->av) << ", ISO policy " << toString(cfg.isoPolicy) << "\n";
    std::cout << "  " << pad("#", 4) << pad("exposure", 14) << pad("ISO", 8) << pad("EV", 8) << "error\n";
    double setSeconds = 0;
    for (std::size_t i = 0; i < plan.shots.size(); ++i) {
        const auto& s = plan.shots[i];
        char ev[32], err[32];
        std::snprintf(ev, sizeof(ev), "%+.2f", s.targetEv);
        std::snprintf(err, sizeof(err), "%+.2f", s.evError);
        std::string exposure = job.strategy == Strategy::ManualTv ? tvLabel(s.tvCode) : formatSeconds(s.seconds);
        std::cout << "  " << pad(std::to_string(i + 1), 4) << pad(exposure, 14) << pad(isoLabel(s.isoCode), 8)
                  << pad(ev, 8) << err << "\n";
        // ~2 s per shot for commands and card writes.
        setSeconds += s.seconds * (cfg.darkFrame ? 2.0 : 1.0) + 2.0 +
                      (cfg.mlu == MluMode::Off ? 0.0 : cfg.mluSettleSeconds);
    }
    std::cout << "  Files per shot: " << job.filesPerShot << ", total exposure per set: "
              << formatSeconds(plan.totalExposureSeconds()) << ", estimated set duration: " << formatSeconds(setSeconds)
              << "\n";
    for (const auto& w : plan.warnings) std::cout << "  Note: " << w << "\n";
    const EdsUInt32 shotsLeft = job.camera->availableShots;
    if (shotsLeft != kUnknown && !plan.shots.empty()) {
        std::cout << "  Card: " << shotsLeft << " shots left = " << shotsLeft / plan.shots.size() << " full set(s)\n";
    }
}

void printChecklist(const Camera& cam, const CameraConfig& cfg) {
    std::cout << "\nPlease check on the camera (these settings cannot be changed via the SDK):\n";
    std::cout << "  - Long exposure noise reduction: " << (cfg.darkFrame ? "ON" : "OFF") << "\n";
    std::cout << "  - High ISO speed noise reduction: OFF (and Multi Shot NR off, if available)\n";
    std::cout << "  - Lens focused manually (MF); shots are released without autofocus\n";
    if (cfg.mlu == MluMode::Manual) std::cout << "  - Mirror lock-up: ENABLED in the camera menu (Custom Functions)\n";
    if (cfg.mlu == MluMode::Off && !cam.mluSupported)
        std::cout << "  - Mirror lock-up: DISABLED in the camera menu\n";

    std::cout << "Detected:\n";
    const bool singleDrive = cam.driveMode == 0x00 || cam.driveMode == 0x06 || cam.driveMode == 0x13;
    std::cout << "  - Drive mode: " << driveModeLabel(cam.driveMode)
              << (cam.driveMode == kUnknown ? "" : (singleDrive ? "  [OK]" : "  [WARNING: use single shot]")) << "\n";
    const bool aebOn = cam.bracket != kUnknown && (cam.bracket & 0x01);
    std::cout << "  - Built-in AEB: " << (cam.bracket == kUnknown ? "n/a" : (aebOn ? "ON  [WARNING: disable it]" : "off  [OK]"))
              << "\n";
}

int roleIndex(RefRole r) {
    return r == RefRole::Brightest ? 0 : (r == RefRole::Average ? 1 : 2);
}

int policyIndex(IsoPolicy p) {
    switch (p) {
    case IsoPolicy::Fixed: return 0;
    case IsoPolicy::Compensate: return 1;
    case IsoPolicy::PreferLowIso: return 2;
    case IsoPolicy::Explicit: return 3;
    }
    return 1;
}

int bulbIndex(BulbMethod m) {
    return m == BulbMethod::Auto ? 0 : (m == BulbMethod::ShutterButton ? 1 : 2);
}

} // namespace

std::string readLine(const std::string& prompt) {
    if (shutdown::requested()) throw shutdown::AbortRequested{};
    std::cout << prompt << std::flush;
    std::string line;
    if (!std::getline(std::cin, line) || shutdown::requested()) throw shutdown::AbortRequested{};
    return trim(line);
}

bool askYesNo(const std::string& prompt, bool def) {
    for (;;) {
        auto a = lower(readLine(prompt + (def ? " [Y/n]: " : " [y/N]: ")));
        if (a.empty()) return def;
        if (a == "y" || a == "yes") return true;
        if (a == "n" || a == "no") return false;
        std::cout << "  Please answer y or n.\n";
    }
}

int askInt(const std::string& prompt, int def, int min, int max) {
    for (;;) {
        auto a = readLine(prompt + " [" + std::to_string(def) + "]: ");
        if (a.empty()) return def;
        try {
            std::size_t used = 0;
            int v = std::stoi(a, &used);
            if (used == a.size() && v >= min && v <= max) return v;
        } catch (...) {
        }
        std::cout << "  Please enter a whole number between " << min << " and " << max << ".\n";
    }
}

double askDouble(const std::string& prompt, double def, double min, double max) {
    for (;;) {
        auto a = readLine(prompt + " [" + num(def) + "]: ");
        if (a.empty()) return def;
        try {
            std::size_t used = 0;
            double v = std::stod(a, &used);
            if (used == a.size() && v >= min && v <= max) return v;
        } catch (...) {
        }
        std::cout << "  Please enter a number between " << num(min) << " and " << num(max) << ".\n";
    }
}

double askDuration(const std::string& prompt, double def, bool allowZero) {
    for (;;) {
        std::string defText = def > 0 ? formatSeconds(def) : "0";
        auto a = readLine(prompt + " [" + defText + "]: ");
        if (a.empty()) return def;
        if (allowZero && a == "0") return 0;
        if (auto d = parseDuration(a)) return *d;
        std::cout << "  Examples: 1/125, 0.5, 30, 30s, 4m, 1m30s" << (allowZero ? ", 0 = none" : "") << "\n";
    }
}

int askChoice(const std::string& prompt, const std::vector<std::string>& options, int def) {
    std::cout << prompt << "\n";
    for (std::size_t i = 0; i < options.size(); ++i) std::cout << "  " << (i + 1) << ") " << options[i] << "\n";
    return askInt("Choice", def + 1, 1, static_cast<int>(options.size())) - 1;
}

bool configureCamera(Camera& cam, CameraConfig& cfg, bool haveSavedConfig, CameraJob& job) {
    std::optional<EdsUInt32> acceptedQuality;
    for (;;) {
        printCameraStatus(cam);

        const auto iq = decodeImageQuality(cam.imageQuality);
        if (!iq.rawOnly && acceptedQuality != cam.imageQuality) {
            std::cout << "\n  WARNING: image quality is " << iq.description << ".\n"
                      << "  RAW only is recommended: in-camera JPEG processing (incl. JPEG noise reduction) costs\n"
                      << "  time after every shot, and RAW+JPEG doubles the files per shot.\n";
            int c = askChoice("How to proceed?",
                              {"Re-read camera after changing the image quality", "Continue anyway", "Exclude this camera"}, 0);
            if (c == 0) { cam.refresh(); continue; }
            if (c == 2) return false;
            acceptedQuality = cam.imageQuality;
        }

        auto strategy = detectStrategy(cam);
        if (!strategy) {
            std::cout << "\n  The camera must be in M (shots up to 30 s) or Bulb (B on the mode dial, or Tv=BULB in M).\n";
            int c = askChoice("How to proceed?", {"Re-read camera after changing the mode", "Exclude this camera"}, 0);
            if (c == 0) { cam.refresh(); continue; }
            return false;
        }
        if (*strategy == Strategy::ManualTv) {
            std::cout << "\nExposure control: shutter speed set via SDK (max. " << tvLabel(0x10)
                      << "). For longer shots switch the camera to Bulb and re-read it.\n";
        } else {
            std::cout << "\nExposure control: bulb, timed by this PC (any duration).\n";
        }

        std::cout << "Aperture (fixed for all shots): " << avLabel(cam.av) << "\n";
        if (!cam.settableAv.empty() && askYesNo("Change aperture?", false)) {
            std::vector<std::string> opts;
            int cur = 0;
            for (std::size_t i = 0; i < cam.settableAv.size(); ++i) {
                opts.push_back(avLabel(cam.settableAv[i]));
                if (cam.settableAv[i] == cam.av) cur = static_cast<int>(i);
            }
            int idx = askChoice("Aperture", opts, cur);
            EdsError e = cam.setU32Blocking(kEdsPropID_Av, cam.settableAv[static_cast<std::size_t>(idx)]);
            if (e != EDS_ERR_OK) std::cout << "  Could not set aperture: " << edsErrorString(e) << "\n";
        }

        const bool camRef = *strategy == Strategy::ManualTv && tvSeconds(cam.tv) && isoValue(cam.iso);
        bool useCamRef = false;
        if (camRef) {
            std::cout << "\nCurrent camera exposure: " << tvLabel(cam.tv) << " @ ISO " << isoLabel(cam.iso) << "\n";
            if (haveSavedConfig) {
                std::cout << "Saved reference: " << formatSeconds(cfg.refSeconds) << " @ ISO " << formatIso(cfg.refIso) << "\n";
            }
            useCamRef = askYesNo("Use the current camera exposure as reference?", !haveSavedConfig);
        } else if (*strategy == Strategy::BulbOnly) {
            std::cout << "\nThe shutter speed cannot be read in Bulb mode; please enter the reference exposure.\n";
        }
        if (useCamRef) {
            cfg.refSeconds = *tvSeconds(cam.tv);
            cfg.refIso = *isoValue(cam.iso);
        } else {
            double isoDef = cfg.refIso;
            if (!haveSavedConfig && isoValue(cam.iso)) isoDef = std::round(*isoValue(cam.iso));
            cfg.refSeconds = askDuration("Reference exposure time (e.g. 1/125, 30, 4m)", cfg.refSeconds, false);
            cfg.refIso = askDouble("Reference ISO", isoDef, 1, 1e7);
        }
        int role = askChoice("The reference exposure is the ...",
                             {"brightest shot (longest exposure)", "average (middle) shot", "darkest shot (shortest exposure)"},
                             roleIndex(cfg.role));
        cfg.role = role == 0 ? RefRole::Brightest : (role == 1 ? RefRole::Average : RefRole::Darkest);

        int policy = askChoice("ISO handling",
                               {"fixed: same ISO for all shots",
                                "compensate: keep the reference ISO, change ISO only where the shutter range is exceeded",
                                "prefer-low-iso: lowest ISO first, raise ISO only beyond the max. exposure time",
                                "explicit: enter time@ISO for each shot"},
                               policyIndex(cfg.isoPolicy));
        cfg.isoPolicy = policy == 0 ? IsoPolicy::Fixed
                      : policy == 1 ? IsoPolicy::Compensate
                      : policy == 2 ? IsoPolicy::PreferLowIso
                                    : IsoPolicy::Explicit;

        if (cfg.isoPolicy == IsoPolicy::Explicit) {
            for (;;) {
                std::string def = formatExplicitShots(cfg.explicitShots);
                auto a = readLine("Shots as time@ISO, comma separated (e.g. 1/4@100, 30@100, 4m@400)" +
                                  (def.empty() ? std::string(": ") : " [" + def + "]: "));
                if (a.empty() && !cfg.explicitShots.empty()) break;
                if (parseExplicitShots(a, cfg.explicitShots)) break;
                std::cout << "  Could not parse the list.\n";
            }
        } else {
            cfg.shots = askInt("Number of shots per set", cfg.shots, 1, 99);
            if (cfg.shots > 1) cfg.evStep = askDouble("EV step between shots", cfg.evStep, 0.1, 6);
            int order = askChoice("Shot order", {"dark to bright", "bright to dark"},
                                  cfg.order == ShotOrder::DarkToBright ? 0 : 1);
            cfg.order = order == 0 ? ShotOrder::DarkToBright : ShotOrder::BrightToDark;
        }
        if (cfg.isoPolicy == IsoPolicy::Compensate || cfg.isoPolicy == IsoPolicy::PreferLowIso) {
            cfg.isoMin = askDouble("Lowest ISO to use (0 = camera minimum)", cfg.isoMin, 0, 1e7);
            cfg.isoMax = askDouble("Highest ISO to use (0 = camera maximum)", cfg.isoMax, 0, 1e7);
        }
        cfg.tMax = askDuration("Maximum exposure time per shot, e.g. against star trails (0 = no limit)", cfg.tMax, true);
        if (*strategy == Strategy::BulbOnly) {
            cfg.minBulbSeconds =
                askDuration("Shortest bulb exposure (PC timing is less accurate below ~1 s)", cfg.minBulbSeconds, false);
        }

        PlanInput in;
        in.strategy = *strategy;
        in.role = cfg.role;
        in.refSeconds = cfg.refSeconds;
        in.refIso = cfg.refIso;
        in.shots = cfg.shots;
        in.evStep = cfg.evStep;
        in.order = cfg.order;
        in.isoPolicy = cfg.isoPolicy;
        in.isoMin = cfg.isoMin;
        in.isoMax = cfg.isoMax;
        in.tMax = cfg.tMax;
        in.minBulbSeconds = cfg.minBulbSeconds;
        in.settableTv.assign(cam.settableTv.begin(), cam.settableTv.end());
        in.settableIso.assign(cam.settableIso.begin(), cam.settableIso.end());
        in.explicitShots = cfg.explicitShots;
        Plan plan = buildPlan(in);
        if (!plan.ok()) {
            std::cout << "\n  ERROR: " << plan.error << "\n";
            int c = askChoice("How to proceed?",
                              {"Edit settings again", "Re-read camera (e.g. after switching to Bulb)", "Exclude this camera"}, 0);
            if (c == 1) cam.refresh();
            if (c == 2) return false;
            continue;
        }

        cfg.darkFrame = askYesNo("Long-exposure noise reduction (dark frame after each shot)? "
                                 "Set it accordingly in the camera menu",
                                 cfg.darkFrame);

        if (cam.mluSupported) {
            int c = askChoice("Mirror lock-up", {"off", "on (enabled via SDK)"}, cfg.mlu == MluMode::Off ? 0 : 1);
            cfg.mlu = c == 1 ? MluMode::Sdk : MluMode::Off;
        } else {
            int c = askChoice("Mirror lock-up (not controllable via SDK on this camera)",
                              {"off", "on (I enable it in the camera menu)"}, cfg.mlu == MluMode::Off ? 0 : 1);
            cfg.mlu = c == 1 ? MluMode::Manual : MluMode::Off;
        }
        if (cfg.mlu != MluMode::Off) {
            cfg.mluSettleSeconds =
                askDouble("Settle time after mirror-up in seconds (camera drops the mirror after ~30 s)",
                          cfg.mluSettleSeconds, 0.1, 24.9);
        }

        if (*strategy == Strategy::BulbOnly) {
            int c = askChoice("Bulb control",
                              {"auto: hold shutter button via SDK, fall back to BulbStart/BulbEnd",
                               "shutter button only", "BulbStart/BulbEnd commands only"},
                              bulbIndex(cfg.bulbMethod));
            cfg.bulbMethod = c == 0 ? BulbMethod::Auto : (c == 1 ? BulbMethod::ShutterButton : BulbMethod::BulbCmd);
        }

        job.camera = &cam;
        job.config = cfg;
        job.strategy = *strategy;
        job.plan = plan;
        job.filesPerShot = iq.known ? iq.filesPerShot : 1;
        printPlan(job);
        printChecklist(cam, cfg);

        int c = askChoice("Ready?", {"Yes, use this camera", "Re-read camera and configure again", "Exclude this camera"}, 0);
        if (c == 0) return true;
        if (c == 2) return false;
        cam.refresh();
    }
}

void configureGlobal(GlobalConfig& global, std::size_t cameraCount) {
    std::cout << "\n=== Session ===\n";
    if (cameraCount > 1) {
        int c = askChoice("Multiple cameras",
                          {"independent: every camera starts its next set as soon as it is done",
                           "synchronized: all cameras start each set together"},
                          global.sync == SyncMode::Independent ? 0 : 1);
        global.sync = c == 0 ? SyncMode::Independent : SyncMode::Synchronized;
    }
    global.sets = askInt("Number of AEB sets (0 = until stopped)", global.sets, 0, 1000000);
    global.setDelaySeconds = askDuration("Pause between sets (0 = none)", global.setDelaySeconds, true);
    global.batteryWarnPercent = askInt("Warn when the battery drops to (%, 0 = never)", global.batteryWarnPercent, 0, 100);
    global.batteryStopPercent =
        askInt("Stop a camera before its next shot when the battery drops to (%, 0 = never)", global.batteryStopPercent, 0, 100);
}

} // namespace hdr::console
