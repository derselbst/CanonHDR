#include "Scheduler.h"

#include "PropertyTables.h"
#include "Sdk.h"
#include "Shutdown.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <string>
#include <thread>

namespace hdr {
namespace {

using Clock = std::chrono::steady_clock;

std::atomic<bool> g_stopAfterSet{false};

constexpr double kCommandRetrySeconds = 10.0;
constexpr double kFileTimeoutMarginSeconds = 30.0;
constexpr double kKeepAliveSeconds = 60.0;
constexpr double kRetryDelaySeconds = 3.0;
constexpr double kBusyRetrySeconds = 0.1;
constexpr double kBulbEndBusyGraceSeconds = 5.0;
constexpr double kProgressSeconds = 60.0;

Clock::duration secs(double s) {
    return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(s));
}

double toSeconds(Clock::duration d) {
    return std::chrono::duration<double>(d).count();
}

std::string fmt(const char* f, double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), f, v);
    return buf;
}

enum class Phase {
    StartSet,
    Configure,
    MirrorUp,
    MirrorSettle,
    Expose,
    Exposing,
    WaitFiles,
    RetryWait,
    SetDone,
    WaitNextSet,
    Barrier,
    Finished
};

} // namespace

struct Scheduler::Runner {
    CameraJob job;
    Phase phase = Phase::StartSet;
    int completedSets = 0;
    int shot = 0;
    int attempts = 0;
    BulbMethod activeBulb = BulbMethod::ShutterButton;
    bool bulbFallbackTried = false;
    bool bulbOpen = false;
    bool uiLocked = false;
    bool pendingRelease = false;
    Clock::time_point deadline{};
    Clock::time_point waitUntil{};
    Clock::time_point nextTry{};
    Clock::time_point exposeStart{};
    Clock::time_point exposeEnd{};
    Clock::time_point bulbEndDue{};
    Clock::time_point lastKeepAlive{};
    Clock::time_point lastProgress{};
    double actualSeconds = 0;
    std::string stopReason;
    EdsUInt32 origTv = kUnknown;
    EdsUInt32 origIso = kUnknown;
    EdsUInt32 origMlu = kUnknown;
    bool tvChanged = false;
    bool isoChanged = false;
    bool mluChanged = false;
    EdsUInt32 batteryWarnedAt = 101;
    bool cardWarned = false;
    EdsUInt32 lastTemp = kUnknown;
    bool tempPaused = false;

    Camera& cam() const { return *job.camera; }
    const PlannedShot& current() const { return job.plan.shots[static_cast<std::size_t>(shot)]; }
    bool bulb() const { return job.strategy == Strategy::BulbOnly; }
};

namespace {

using Runner = Scheduler::Runner;

void say(const Runner& r, const std::string& msg) {
    std::cout << localTimestamp(false).substr(11) << " [" << r.cam().label() << "] " << msg << std::endl;
}

std::string shotDesc(const Runner& r) {
    const auto& s = r.current();
    std::string exposure = r.bulb() ? formatSeconds(s.seconds) : tvLabel(s.tvCode);
    return "set " + std::to_string(r.completedSets + 1) + " shot " + std::to_string(r.shot + 1) + "/" +
           std::to_string(r.job.plan.shots.size()) + " (" + exposure + " @ ISO " + isoLabel(s.isoCode) + ")";
}

void enter(Runner& r, Phase p, Clock::time_point now) {
    r.phase = p;
    r.deadline = now + secs(kCommandRetrySeconds);
    r.nextTry = now;
}

void finish(Runner& r, const std::string& reason) {
    r.phase = Phase::Finished;
    r.stopReason = reason;
    say(r, "finished: " + reason);
}

void writeLog(ShotLog& log, const Runner& r, const std::string& status) {
    const auto& s = r.current();
    ShotRecord rec;
    rec.camera = r.cam().productName();
    rec.bodyId = r.cam().bodyId();
    rec.set = r.completedSets + 1;
    rec.shot = r.shot + 1;
    rec.strategy = toString(r.job.strategy);
    if (r.bulb()) rec.strategy += std::string("/") + toString(r.activeBulb);
    rec.plannedSeconds = s.seconds;
    rec.actualSeconds = r.actualSeconds;
    rec.iso = isoLabel(s.isoCode);
    rec.av = avLabel(r.cam().av);
    rec.targetEv = s.targetEv;
    rec.evError = s.evError;
    rec.mlu = toString(r.job.config.mlu);
    rec.settleSeconds = r.job.config.mlu == MluMode::Off ? 0 : r.job.config.mluSettleSeconds;
    rec.darkFrame = r.job.config.darkFrame;
    rec.battery = batteryLabel(r.cam().battery);
    rec.temperature = r.cam().tempSupported ? tempStatusLabel(r.cam().tempStatus) : "";
    rec.files = r.cam().events().files;
    rec.status = status;
    log.write(rec);
}

void failShot(Runner& r, ShotLog& log, const std::string& reason, Clock::time_point now) {
    say(r, shotDesc(r) + " FAILED: " + reason);
    writeLog(log, r, "failed: " + reason);
    r.pendingRelease = true;
    if (r.attempts < 1) {
        ++r.attempts;
        r.phase = Phase::RetryWait;
        r.waitUntil = now + secs(kRetryDelaySeconds);
        say(r, "retrying shot in " + fmt("%.0f", kRetryDelaySeconds) + " s");
    } else {
        finish(r, "shot failed twice (" + reason + ")");
    }
}

// Schedules a retry while the camera is busy; otherwise fails the shot.
void retryOrFail(Runner& r, ShotLog& log, EdsError err, Clock::time_point now, const std::string& what) {
    if (err == EDS_ERR_DEVICE_BUSY && now < r.deadline) {
        r.nextTry = now + secs(kBusyRetrySeconds);
        return;
    }
    failShot(r, log, what + ": " + edsErrorString(err), now);
}

void shotDone(Runner& r, ShotLog& log, Clock::time_point now, const std::string& status) {
    std::string files;
    for (const auto& f : r.cam().events().files) files += (files.empty() ? "" : ", ") + f;
    std::string actual = r.bulb() ? ", actual " + fmt("%.3f", r.actualSeconds) + " s" : "";
    say(r, shotDesc(r) + " done" + actual + (files.empty() ? "" : " -> " + files));
    writeLog(log, r, status);
    r.attempts = 0;
    ++r.shot;
    if (r.shot >= static_cast<int>(r.job.plan.shots.size())) {
        r.phase = Phase::SetDone;
    } else {
        enter(r, Phase::Configure, now);
    }
}

void startExposure(Runner& r, ShotLog& log, Clock::time_point now) {
    Camera& cam = r.cam();
    const auto& s = r.current();
    const auto& cfg = r.job.config;
    cam.resetShotEvents();

    if (!r.bulb()) {
        EdsError e = cam.pressShutterFully();
        if (e != EDS_ERR_OK) return retryOrFail(r, log, e, now, "shutter release failed");
        r.pendingRelease = true;
        r.exposeStart = now;
        r.actualSeconds = s.seconds;
        r.phase = Phase::WaitFiles;
        r.deadline = now + secs(s.seconds * (cfg.darkFrame ? 2.0 : 1.0) + kFileTimeoutMarginSeconds);
        say(r, shotDesc(r) + " exposing");
        return;
    }

    if (r.activeBulb == BulbMethod::BulbCmd && !r.uiLocked) {
        EdsError e = cam.statusCommand(kEdsCameraStatusCommand_UILock);
        if (e == EDS_ERR_DEVICE_BUSY) return retryOrFail(r, log, e, now, "UI lock failed");
        r.uiLocked = e == EDS_ERR_OK;
    }

    const auto t0 = Clock::now();
    EdsError e = r.activeBulb == BulbMethod::ShutterButton ? cam.pressShutterFully()
                                                           : cam.sendCommand(kEdsCameraCommand_BulbStart, 0);
    const auto t1 = Clock::now();
    if (e == EDS_ERR_OK) {
        const auto latency = t1 - t0;
        r.bulbOpen = true;
        r.exposeStart = t0 + latency / 2;
        // Assume the end command has the same latency; send it early by half of it.
        r.exposeEnd = r.exposeStart + secs(s.seconds) - latency / 2;
        r.bulbEndDue = r.exposeEnd;
        r.lastProgress = t1;
        r.phase = Phase::Exposing;
        say(r, shotDesc(r) + " bulb exposing");
        return;
    }
    if (e != EDS_ERR_DEVICE_BUSY && cfg.bulbMethod == BulbMethod::Auto && r.activeBulb == BulbMethod::ShutterButton &&
        !r.bulbFallbackTried) {
        r.bulbFallbackTried = true;
        r.activeBulb = BulbMethod::BulbCmd;
        say(r, "bulb via shutter button failed (" + edsErrorString(e) + "), switching to BulbStart/BulbEnd");
        r.nextTry = now;
        return;
    }
    retryOrFail(r, log, e, now, "bulb start failed");
}

// Returns false if the camera stayed busy and the end must be retried.
bool sendBulbEnd(Runner& r, bool lastResort) {
    Camera& cam = r.cam();
    const auto t0 = Clock::now();
    EdsError e = r.activeBulb == BulbMethod::ShutterButton ? cam.releaseShutter()
                                                           : cam.sendCommand(kEdsCameraCommand_BulbEnd, 0);
    const auto t1 = Clock::now();
    if (e == EDS_ERR_DEVICE_BUSY && !lastResort) return false;
    if (e != EDS_ERR_OK) {
        say(r, "WARNING: ending bulb failed (" + edsErrorString(e) + "), trying all release commands");
        cam.releaseShutter();
        cam.sendCommand(kEdsCameraCommand_BulbEnd, 0);
    }
    r.bulbOpen = false;
    r.actualSeconds = toSeconds((t0 + (t1 - t0) / 2) - r.exposeStart);
    if (r.uiLocked) {
        cam.statusCommand(kEdsCameraStatusCommand_UIUnLock);
        r.uiLocked = false;
    }
    return true;
}

void endExposure(Runner& r, Clock::time_point now) {
    const bool lastResort = now - r.bulbEndDue > secs(kBulbEndBusyGraceSeconds);
    if (!sendBulbEnd(r, lastResort)) return;
    r.phase = Phase::WaitFiles;
    r.deadline = now + secs((r.job.config.darkFrame ? r.current().seconds : 0.0) + kFileTimeoutMarginSeconds);
}

bool idlePhase(Phase p) {
    return p == Phase::StartSet || p == Phase::Configure || p == Phase::RetryWait || p == Phase::WaitNextSet ||
           p == Phase::Barrier;
}

// Prints battery/card/temperature warnings once per change; returns true while shooting is prohibited.
bool checkHealth(Runner& r, const GlobalConfig& global) {
    Camera& cam = r.cam();
    if (cam.battery <= 100 && global.batteryWarnPercent > 0 &&
        cam.battery <= static_cast<EdsUInt32>(global.batteryWarnPercent) && cam.battery < r.batteryWarnedAt) {
        r.batteryWarnedAt = cam.battery;
        say(r, "WARNING: battery low (" + batteryLabel(cam.battery) + ")");
    }

    const auto perSet = static_cast<EdsUInt32>(r.job.plan.shots.size());
    if (cam.availableShots != kUnknown && global.cardWarnSets > 0 && !r.cardWarned &&
        cam.availableShots < perSet * static_cast<EdsUInt32>(global.cardWarnSets)) {
        r.cardWarned = true;
        say(r, "WARNING: card almost full: " + std::to_string(cam.availableShots) + " shots left (~" +
                   std::to_string(cam.availableShots / perSet) + " full sets)");
    }

    if (!cam.tempSupported || cam.tempStatus == kUnknown) return false;
    if (cam.tempStatus != r.lastTemp) {
        const bool normal = (cam.tempStatus & 0xFFFF) == kTempNormal;
        if (!normal) say(r, "WARNING: temperature status: " + tempStatusLabel(cam.tempStatus));
        else if (r.lastTemp != kUnknown) say(r, "temperature status back to normal");
        r.lastTemp = cam.tempStatus;
    }
    return (cam.tempStatus & 0xFFFF) == kTempShootingProhibited;
}

void step(Runner& r, ShotLog& log, const GlobalConfig& global, Clock::time_point now) {
    if (r.phase == Phase::Finished) return;
    Camera& cam = r.cam();
    auto& ev = cam.events();

    if (ev.shutdown) {
        r.bulbOpen = false;
        r.pendingRelease = false;
        finish(r, "camera disconnected or switched off");
        return;
    }

    if (r.phase == Phase::Exposing) {
        if (now >= r.exposeEnd) {
            endExposure(r, now);
        } else if (now - r.lastProgress >= secs(kProgressSeconds)) {
            r.lastProgress = now;
            say(r, "  " + formatSeconds(toSeconds(r.exposeEnd - now)) + " remaining");
        }
        return;
    }

    if (r.pendingRelease) {
        EdsError e = cam.releaseShutter();
        if (e == EDS_ERR_DEVICE_BUSY) return;
        r.pendingRelease = false;
    }

    const double pollSeconds = r.tempPaused ? 10.0 : kKeepAliveSeconds;
    if (idlePhase(r.phase) && (ev.willShutDown || now - r.lastKeepAlive >= secs(pollSeconds))) {
        cam.extendShutDownTimer();
        cam.pollStatus();
        ev.willShutDown = false;
        r.lastKeepAlive = now;
    }

    const bool tooHot = checkHealth(r, global);
    if (r.phase == Phase::StartSet || r.phase == Phase::Configure) {
        if (global.batteryStopPercent > 0 && cam.battery <= static_cast<EdsUInt32>(global.batteryStopPercent)) {
            return finish(r, "battery critically low (" + batteryLabel(cam.battery) + ")");
        }
        if (tooHot) {
            if (!global.tempPause) return finish(r, "camera too hot, shooting prohibited");
            if (!r.tempPaused) say(r, "paused: camera too hot, waiting until shooting is allowed again");
            r.tempPaused = true;
            return;
        }
        if (r.tempPaused) {
            r.tempPaused = false;
            say(r, "resuming");
            enter(r, r.phase, now);
        }
    }

    if (now < r.nextTry) return;

    switch (r.phase) {
    case Phase::StartSet:
        if (g_stopAfterSet) return finish(r, "stopped by user");
        if (cam.availableShots != kUnknown && cam.availableShots < r.job.plan.shots.size()) {
            return finish(r, "only " + std::to_string(cam.availableShots) + " shots left on the card");
        }
        r.shot = 0;
        r.attempts = 0;
        say(r, "starting set " + std::to_string(r.completedSets + 1) +
                   (global.sets > 0 ? " of " + std::to_string(global.sets) : ""));
        enter(r, Phase::Configure, now);
        break;

    case Phase::Configure: {
        const auto& s = r.current();
        if (!r.bulb() && cam.tv != s.tvCode) {
            EdsError e = cam.setU32(kEdsPropID_Tv, s.tvCode);
            if (e != EDS_ERR_OK) return retryOrFail(r, log, e, now, "cannot set shutter speed");
            r.tvChanged = true;
        }
        if (cam.iso != s.isoCode) {
            EdsError e = cam.setU32(kEdsPropID_ISOSpeed, s.isoCode);
            if (e != EDS_ERR_OK) return retryOrFail(r, log, e, now, "cannot set ISO");
            r.isoChanged = true;
        }
        enter(r, r.job.config.mlu == MluMode::Off ? Phase::Expose : Phase::MirrorUp, now);
        break;
    }

    case Phase::MirrorUp: {
        cam.resetShotEvents();
        EdsError e = cam.pressShutterFully();
        if (e != EDS_ERR_OK) return retryOrFail(r, log, e, now, "mirror lock-up release failed");
        r.pendingRelease = true;
        r.phase = Phase::MirrorSettle;
        r.waitUntil = now + secs(r.job.config.mluSettleSeconds);
        break;
    }

    case Phase::MirrorSettle:
        if (now >= r.waitUntil) enter(r, Phase::Expose, now);
        break;

    case Phase::Expose:
        startExposure(r, log, now);
        break;

    case Phase::WaitFiles:
        if (ev.captureError) {
            return failShot(r, log, "camera reported capture error " + std::to_string(ev.captureErrorCode), now);
        }
        if (ev.filesCreated >= r.job.filesPerShot) return shotDone(r, log, now, "ok");
        if (now >= r.deadline) {
            if (ev.filesCreated > 0) return shotDone(r, log, now, "ok (fewer files than expected)");
            if (r.bulb() && r.job.config.bulbMethod == BulbMethod::Auto &&
                r.activeBulb == BulbMethod::ShutterButton && !r.bulbFallbackTried) {
                r.bulbFallbackTried = true;
                r.activeBulb = BulbMethod::BulbCmd;
                say(r, "no image received; retrying with BulbStart/BulbEnd commands");
                return enter(r, Phase::Configure, now);
            }
            failShot(r, log, "no image file received within timeout", now);
        }
        break;

    case Phase::RetryWait:
        if (now >= r.waitUntil) enter(r, Phase::Configure, now);
        break;

    case Phase::SetDone:
        ++r.completedSets;
        say(r, "set " + std::to_string(r.completedSets) + " complete");
        if (global.sets > 0 && r.completedSets >= global.sets) {
            finish(r, "all " + std::to_string(global.sets) + " sets done");
        } else if (g_stopAfterSet) {
            finish(r, "stopped by user");
        } else if (global.sync == SyncMode::Synchronized) {
            r.phase = Phase::Barrier;
        } else {
            r.phase = Phase::WaitNextSet;
            r.waitUntil = now + secs(global.setDelaySeconds);
        }
        break;

    case Phase::WaitNextSet:
        if (now >= r.waitUntil) r.phase = Phase::StartSet;
        break;

    case Phase::Barrier:
        if (g_stopAfterSet) finish(r, "stopped by user");
        break;

    case Phase::Exposing:
    case Phase::Finished:
        break;
    }
}

void prepare(Runner& r, Clock::time_point now) {
    Camera& cam = r.cam();
    const auto& cfg = r.job.config;
    r.origTv = cam.tv;
    r.origIso = cam.iso;
    r.origMlu = cam.mluSetting;
    r.activeBulb = cfg.bulbMethod == BulbMethod::BulbCmd ? BulbMethod::BulbCmd : BulbMethod::ShutterButton;
    r.lastKeepAlive = now;

    if (cam.mluSupported && cfg.mlu != MluMode::Manual) {
        const EdsUInt32 want = cfg.mlu == MluMode::Sdk ? kEdsMirrorUpSettingOn : kEdsMirrorUpSettingOff;
        if (cam.mluSetting != want) {
            EdsError e = cam.setU32Blocking(kEdsPropID_MirrorUpSetting, want);
            if (e == EDS_ERR_OK) {
                r.mluChanged = true;
                say(r, std::string("mirror lock-up ") + (want ? "enabled" : "disabled") + " via SDK");
            } else {
                finish(r, std::string("cannot ") + (want ? "enable" : "disable") +
                              " mirror lock-up: " + edsErrorString(e));
            }
        }
    }
}

void abortRunner(Runner& r, ShotLog& log, bool hurry) {
    if (r.phase == Phase::Finished && !r.bulbOpen) return;
    Camera& cam = r.cam();
    const int timeoutMs = hurry ? 1000 : 3000;
    if (r.bulbOpen) {
        auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
        while (!sendBulbEnd(r, Clock::now() >= deadline)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        say(r, "exposure ended early after " + fmt("%.1f", r.actualSeconds) + " s");
        writeLog(log, r, "aborted (exposure ended early)");
    } else if (r.pendingRelease || r.phase == Phase::MirrorSettle || r.phase == Phase::MirrorUp) {
        cam.commandBlocking(kEdsCameraCommand_PressShutterButton, kEdsCameraCommand_ShutterButton_OFF, timeoutMs);
        if (r.phase == Phase::MirrorSettle) say(r, "mirror is up; the camera lowers it automatically after ~30 s");
    }
    if (r.uiLocked) {
        cam.statusCommand(kEdsCameraStatusCommand_UIUnLock);
        r.uiLocked = false;
    }
    if (r.phase == Phase::WaitFiles) say(r, "the camera may still be writing the last image");
    if (r.phase != Phase::Finished) {
        r.phase = Phase::Finished;
        r.stopReason = std::string("aborted (") + shutdown::reason() + ")";
    }
}

void restore(Runner& r, int timeoutMs) {
    Camera& cam = r.cam();
    auto restoreOne = [&](bool changed, EdsPropertyID id, EdsUInt32 orig, EdsUInt32 current, const char* name) {
        if (!changed || orig == kUnknown || orig == current) return;
        EdsError e = cam.setU32Blocking(id, orig, timeoutMs);
        if (e != EDS_ERR_OK) say(r, std::string("could not restore ") + name + ": " + edsErrorString(e));
    };
    // Bulb (and Auto) cannot be set via the SDK.
    if (tvSeconds(r.origTv)) restoreOne(r.tvChanged, kEdsPropID_Tv, r.origTv, cam.tv, "shutter speed");
    if (isoValue(r.origIso)) restoreOne(r.isoChanged, kEdsPropID_ISOSpeed, r.origIso, cam.iso, "ISO");
    if (r.job.config.mluRestore) {
        restoreOne(r.mluChanged, kEdsPropID_MirrorUpSetting, r.origMlu, cam.mluSetting, "mirror lock-up setting");
    }
}

} // namespace

Scheduler::Scheduler(std::vector<CameraJob> jobs, GlobalConfig global, ShotLog& log)
    : jobs_(std::move(jobs)), global_(global), log_(log) {}

void Scheduler::run() {
    std::vector<Runner> runners;
    const auto start = Clock::now();
    for (const auto& job : jobs_) {
        Runner r;
        r.job = job;
        runners.push_back(r);
    }
    for (auto& r : runners) prepare(r, start);

    g_stopAfterSet = false;
    // Detached: a thread blocked in getline cannot be joined; it only touches the global atomic.
    std::thread([] {
        std::string line;
        while (std::getline(std::cin, line)) {
            if (line == "q" || line == "Q") {
                g_stopAfterSet = true;
                std::cout << "Stopping after the current set (Ctrl+C aborts immediately)." << std::endl;
            }
        }
    }).detach();

    std::cout << "\nRunning. Type q + Enter to stop after the current set, Ctrl+C to abort immediately.\n"
              << std::endl;

    bool aborted = false;
    for (;;) {
        Sdk::pumpEvents();
        const auto now = Clock::now();
        for (auto& r : runners) {
            r.cam().processPendingEvents();
            step(r, log_, global_, now);
        }

        if (global_.sync == SyncMode::Synchronized) {
            bool anyActive = false, allAtBarrier = true;
            for (const auto& r : runners) {
                if (r.phase == Phase::Finished) continue;
                anyActive = true;
                allAtBarrier = allAtBarrier && r.phase == Phase::Barrier;
            }
            if (anyActive && allAtBarrier) {
                for (auto& r : runners) {
                    if (r.phase != Phase::Barrier) continue;
                    r.phase = Phase::WaitNextSet;
                    r.waitUntil = now + secs(global_.setDelaySeconds);
                }
            }
        }

        if (std::all_of(runners.begin(), runners.end(), [](const Runner& r) { return r.phase == Phase::Finished; })) {
            break;
        }
        if (shutdown::requested()) {
            aborted = true;
            break;
        }

        auto sleep = std::chrono::milliseconds(10);
        for (const auto& r : runners) {
            if (r.phase != Phase::Exposing) continue;
            auto remaining = r.exposeEnd - Clock::now();
            sleep = std::min(sleep, remaining < std::chrono::milliseconds(30) ? std::chrono::milliseconds(1)
                                                                              : std::chrono::milliseconds(5));
        }
        std::this_thread::sleep_for(sleep);
    }

    const bool hurry = shutdown::urgent() || shutdown::forced();
    if (aborted) {
        std::cout << "\nStop requested (" << shutdown::reason() << "): ending exposures..." << std::endl;
        for (auto& r : runners) abortRunner(r, log_, hurry);
    }
    if (!hurry) {
        for (auto& r : runners) restore(r, aborted ? 2000 : 10000);
    }

    std::cout << "\nSummary:" << std::endl;
    for (const auto& r : runners) {
        std::cout << "  " << r.cam().label() << ": " << r.completedSets << " complete set(s); " << r.stopReason
                  << std::endl;
    }
}

} // namespace hdr
