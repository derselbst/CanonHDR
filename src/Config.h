#pragma once

#include "ExposurePlan.h"

#include <map>
#include <string>
#include <utility>
#include <vector>
#include <iostream>

namespace hdr {

// Auto = hold shutter button via SDK, fall back to BulbStart/BulbEnd if that fails.
enum class BulbMethod { Auto, ShutterButton, BulbCmd };
enum class MluMode { Off, Sdk, Manual };
enum class SyncMode { Independent, Synchronized };

struct CameraConfig {
    std::string bodyId;
    std::string name;
    RefRole role = RefRole::Average;
    double refSeconds = 30.0;
    double refIso = 400.0;
    int shots = 5;
    double evStep = 2.0;
    ShotOrder order = ShotOrder::DarkToBright;
    IsoPolicy isoPolicy = IsoPolicy::Compensate;
    double isoMin = 0;
    double isoMax = 0;
    double tMax = 0;
    double minBulbSeconds = 1.0;
    std::vector<std::pair<double, double>> explicitShots;
    bool darkFrame = false;
    BulbMethod bulbMethod = BulbMethod::Auto;
    MluMode mlu = MluMode::Off;
    double mluSettleSeconds = 2.0;
    bool mluRestore = true;

    std::string label() const {
        std::string l = name.empty() ? "Camera" : name;
        if (!bodyId.empty()) l += " [" + bodyId + "]";
        return l;
    }

    void print() {
        std::cout << "\n=== " << this->label() << " ===\n";
        std::cout << "  Ref Shutter:         " << (this->refSeconds) << "\n";
        std::cout << "  Ref ISO:             " << (this->refIso) << "\n";
        std::cout << "  AEB Shots:           " << this->shots << "\n";
        std::cout << "  AEV EV Steps:        " << this->evStep << "\n";
        std::cout << "  Mirror lock-up:      " << (this->mlu == MluMode::Off ? "Off\n" : ((this->mlu == MluMode::Sdk) ? "Manual\n" : "SDK\n"));
    }

};

struct GlobalConfig {
    SyncMode sync = SyncMode::Independent;
    int sets = 0; // 0 = until stopped
    double setDelaySeconds = 0;
    int batteryWarnPercent = 20; // 0 = no warning
    int batteryStopPercent = 0;  // 0 = never stop; checked before each shot
    int cardWarnSets = 2;        // warn when fewer full sets fit on the card
    bool tempPause = true;       // pause while the camera prohibits shooting (else stop that camera)
};

struct AppConfig {
    GlobalConfig global;
    std::map<std::string, CameraConfig> cameras; // keyed by body id
};

bool loadConfig(const std::string& path, AppConfig& out, std::string& error);
bool saveConfig(const std::string& path, const AppConfig& cfg, std::string& error);

const char* toString(BulbMethod v);
const char* toString(MluMode v);
const char* toString(SyncMode v);

std::string formatExplicitShots(const std::vector<std::pair<double, double>>& shots);
bool parseExplicitShots(const std::string& text, std::vector<std::pair<double, double>>& out);

} // namespace hdr
