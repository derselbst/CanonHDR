#include "Camera.h"
#include "Config.h"
#include "Console.h"
#include "PropertyTables.h"
#include "Scheduler.h"
#include "Sdk.h"
#include "ShotLog.h"
#include "Shutdown.h"

#include <cctype>
#include <filesystem>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace hdr;

namespace {

struct Options {
    std::string configPath = "canonhdr.ini";
    bool configGiven = false;
    std::string logDir = ".";
};

void printUsage() {
    std::cout << "Usage: canonhdr [--config <file.ini>] [--log-dir <dir>]\n"
                 "  --config   load settings from this INI file (default: canonhdr.ini, offered if present)\n"
                 "  --log-dir  directory for the per-session CSV shot log (default: current directory)\n";
}

// Stable INI key per camera: serial number, else sanitized model name.
std::string cameraKey(const Camera& cam, std::set<std::string>& used) {
    std::string base = cam.bodyId();
    if (base.empty()) {
        for (char c : cam.productName()) base += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
        if (base.empty()) base = "camera";
    }
    std::string key = base;
    for (int i = 2; used.count(key); ++i) key = base + "-" + std::to_string(i);
    used.insert(key);
    return key;
}

int runApp(const Options& opt) {
    Sdk sdk;
    if (!sdk.ok()) {
        std::cerr << "EdsInitializeSDK failed: " << edsErrorString(sdk.error()) << "\n";
        return 1;
    }

    std::string err;
    auto cameras = sdk.enumerateCameras(err);
    if (!err.empty()) std::cerr << err << "\n";
    if (cameras.empty()) {
        std::cerr << "No camera detected. Connect the camera via USB, switch it on and close EOS Utility.\n";
        return 1;
    }

    std::vector<Camera*> opened;
    for (auto& cam : cameras) {
        EdsError e = cam->open();
        if (e != EDS_ERR_OK && !cam->isOpen()) {
            std::cerr << "Cannot open session with " << cam->label() << ": " << edsErrorString(e) << "\n";
            continue;
        }
        if (e != EDS_ERR_OK) {
            std::cerr << "Warning: " << cam->label() << ": cannot set 'save to camera': " << edsErrorString(e) << "\n";
        }
        opened.push_back(cam.get());
    }
    if (opened.empty()) return 1;
    std::cout << opened.size() << " camera(s) connected.\n";

    AppConfig app;
    bool haveSaved = false;
    if (opt.configGiven) {
        if (!loadConfig(opt.configPath, app, err)) {
            std::cerr << err << "\n";
            return 1;
        }
        haveSaved = true;
    } else if (std::filesystem::exists(opt.configPath) &&
               console::askYesNo("Load saved settings from " + opt.configPath + "?", true)) {
        haveSaved = loadConfig(opt.configPath, app, err);
        if (!haveSaved)
        {
            std::cerr << err << " (ignored)\n";
        }
    }
    if (haveSaved)
    {
        for (auto& camCfg : app.cameras)
        {
            camCfg.second.print();
        }
    }

    std::set<std::string> usedKeys;
    std::vector<CameraJob> jobs;
    for (Camera* cam : opened) {
        const std::string key = cameraKey(*cam, usedKeys);
        const bool saved = haveSaved && app.cameras.count(key) > 0;
        CameraConfig cfg = saved ? app.cameras[key] : CameraConfig{};
        cfg.bodyId = key;
        cfg.name = cam->productName();
        CameraJob job;
        if (console::configureCamera(*cam, cfg, saved, job)) {
            jobs.push_back(job);
            app.cameras[key] = cfg;
        }
    }
    if (jobs.empty()) {
        std::cout << "No camera configured.\n";
        return 1;
    }

    console::configureGlobal(app.global, jobs.size());

    for (const auto& job : jobs) {
        const Camera& cam = *job.camera;
        const auto perSet = static_cast<EdsUInt32>(job.plan.shots.size());
        if (app.global.sets > 0 && cam.availableShots != kUnknown &&
            cam.availableShots < perSet * static_cast<EdsUInt32>(app.global.sets)) {
            std::cout << "WARNING: " << cam.label() << ": card holds only " << cam.availableShots / perSet << " of "
                      << app.global.sets << " sets.\n";
        }
        if (app.global.batteryWarnPercent > 0 && cam.battery <= 100 &&
            cam.battery <= static_cast<EdsUInt32>(app.global.batteryWarnPercent)) {
            std::cout << "WARNING: " << cam.label() << ": battery low (" << batteryLabel(cam.battery) << ").\n";
        }
        if (cam.tempSupported && cam.tempStatus != kUnknown && (cam.tempStatus & 0xFFFF) != kTempNormal) {
            std::cout << "WARNING: " << cam.label() << ": temperature status: " << tempStatusLabel(cam.tempStatus) << ".\n";
        }
    }

    if (console::askYesNo("Save settings to " + opt.configPath + "?", true)) {
        if (saveConfig(opt.configPath, app, err)) std::cout << "Saved.\n";
        else std::cerr << err << "\n";
    }

    ShotLog log;
    if (log.open(opt.logDir)) std::cout << "Shot log: " << log.path() << "\n";
    else std::cerr << "Warning: cannot create shot log in " << opt.logDir << "\n";

    if (!console::askYesNo("Start shooting?", true)) return 0;

    Scheduler scheduler(std::move(jobs), app.global, log);
    scheduler.run();
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    Options opt;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if ((a == "--config" || a == "-c") && i + 1 < argc) {
            opt.configPath = argv[++i];
            opt.configGiven = true;
        } else if (a == "--log-dir" && i + 1 < argc) {
            opt.logDir = argv[++i];
        } else if (a == "--help" || a == "-h") {
            printUsage();
            return 0;
        } else {
            std::cerr << "Unknown argument: " << a << "\n";
            printUsage();
            return 2;
        }
    }

    shutdown::install();
    std::cout << "CanonHDR - long-exposure AEB intervalometer for Canon EOS\n";

    int rc = 0;
    try {
        rc = runApp(opt);
    } catch (const shutdown::AbortRequested&) {
        std::cout << "\nAborted (" << shutdown::reason() << ").\n";
        rc = 130;
    }
    // Sessions are closed and the SDK terminated by now (RAII inside runApp).
    shutdown::notifyCleanupDone();
    return rc;
}
