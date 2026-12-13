#include "Config.h"

#include "PropertyTables.h"

#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace hdr {
namespace {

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

std::string num(double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.6g", v);
    return buf;
}

bool parseDouble(const std::string& s, double& out) {
    try {
        std::size_t used = 0;
        out = std::stod(s, &used);
        return used == s.size();
    } catch (...) {
        return false;
    }
}

bool parseInt(const std::string& s, int& out) {
    try {
        std::size_t used = 0;
        out = std::stoi(s, &used);
        return used == s.size();
    } catch (...) {
        return false;
    }
}

bool parseBool(const std::string& s, bool& out) {
    auto v = lower(s);
    if (v == "1" || v == "true" || v == "yes" || v == "on") { out = true; return true; }
    if (v == "0" || v == "false" || v == "no" || v == "off") { out = false; return true; }
    return false;
}

template <typename E, std::size_t N>
bool parseEnum(const std::string& s, E& out, const E (&values)[N]) {
    auto v = lower(s);
    for (E e : values) {
        if (v == toString(e)) { out = e; return true; }
    }
    return false;
}

bool parseTime(const std::string& s, double& out) {
    if (s == "0") { out = 0; return true; }
    auto d = parseDuration(s);
    if (!d) return false;
    out = *d;
    return true;
}

bool applyGlobal(GlobalConfig& g, const std::string& key, const std::string& val) {
    if (key == "sync") return parseEnum(val, g.sync, {SyncMode::Independent, SyncMode::Synchronized});
    if (key == "sets") return parseInt(val, g.sets) && g.sets >= 0;
    if (key == "set_delay_s") return parseTime(val, g.setDelaySeconds);
    if (key == "battery_warn_pct") return parseInt(val, g.batteryWarnPercent) && g.batteryWarnPercent >= 0 && g.batteryWarnPercent <= 100;
    if (key == "battery_stop_pct") return parseInt(val, g.batteryStopPercent) && g.batteryStopPercent >= 0 && g.batteryStopPercent <= 100;
    if (key == "card_warn_sets") return parseInt(val, g.cardWarnSets) && g.cardWarnSets >= 0;
    if (key == "temp_pause") return parseBool(val, g.tempPause);
    return false;
}

bool applyCamera(CameraConfig& c, const std::string& key, const std::string& val) {
    if (key == "name") { c.name = val; return true; }
    if (key == "role") return parseEnum(val, c.role, {RefRole::Brightest, RefRole::Average, RefRole::Darkest});
    if (key == "t_ref") return parseTime(val, c.refSeconds) && c.refSeconds > 0;
    if (key == "iso_ref") return parseDouble(val, c.refIso);
    if (key == "shots") return parseInt(val, c.shots);
    if (key == "ev_step") return parseDouble(val, c.evStep);
    if (key == "order") return parseEnum(val, c.order, {ShotOrder::DarkToBright, ShotOrder::BrightToDark});
    if (key == "iso_policy")
        return parseEnum(val, c.isoPolicy,
                         {IsoPolicy::Fixed, IsoPolicy::Compensate, IsoPolicy::PreferLowIso, IsoPolicy::Explicit});
    if (key == "iso_min") return parseDouble(val, c.isoMin);
    if (key == "iso_max") return parseDouble(val, c.isoMax);
    if (key == "t_max") return parseTime(val, c.tMax);
    if (key == "min_bulb_s") return parseTime(val, c.minBulbSeconds);
    if (key == "explicit") return parseExplicitShots(val, c.explicitShots);
    if (key == "dark_frame") return parseBool(val, c.darkFrame);
    if (key == "bulb_method")
        return parseEnum(val, c.bulbMethod, {BulbMethod::Auto, BulbMethod::ShutterButton, BulbMethod::BulbCmd});
    if (key == "mlu") return parseEnum(val, c.mlu, {MluMode::Off, MluMode::Sdk, MluMode::Manual});
    if (key == "mlu_settle_s") return parseTime(val, c.mluSettleSeconds);
    if (key == "mlu_restore") return parseBool(val, c.mluRestore);
    return false;
}

} // namespace

const char* toString(BulbMethod v) {
    switch (v) {
    case BulbMethod::Auto: return "auto";
    case BulbMethod::ShutterButton: return "shutter_button";
    case BulbMethod::BulbCmd: return "bulb_cmd";
    }
    return "?";
}

const char* toString(MluMode v) {
    switch (v) {
    case MluMode::Off: return "off";
    case MluMode::Sdk: return "sdk";
    case MluMode::Manual: return "manual";
    }
    return "?";
}

const char* toString(SyncMode v) {
    return v == SyncMode::Independent ? "independent" : "synchronized";
}

std::string formatExplicitShots(const std::vector<std::pair<double, double>>& shots) {
    std::string out;
    for (const auto& [t, iso] : shots) {
        if (!out.empty()) out += ", ";
        out += num(t) + "@" + num(iso);
    }
    return out;
}

bool parseExplicitShots(const std::string& text, std::vector<std::pair<double, double>>& out) {
    std::vector<std::pair<double, double>> result;
    std::stringstream ss(text);
    std::string item;
    while (std::getline(ss, item, ',')) {
        item = trim(item);
        if (item.empty()) continue;
        auto at = item.find('@');
        if (at == std::string::npos) return false;
        auto t = parseDuration(trim(item.substr(0, at)));
        double iso = 0;
        if (!t || !parseDouble(trim(item.substr(at + 1)), iso) || iso <= 0) return false;
        result.emplace_back(*t, iso);
    }
    if (result.empty()) return false;
    out = std::move(result);
    return true;
}

bool loadConfig(const std::string& path, AppConfig& out, std::string& error) {
    std::ifstream f(path);
    if (!f) {
        error = "Cannot open " + path;
        return false;
    }
    AppConfig cfg;
    std::string line, section;
    int lineNo = 0;
    while (std::getline(f, line)) {
        ++lineNo;
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        if (line.front() == '[') {
            if (line.back() != ']') {
                error = path + ":" + std::to_string(lineNo) + ": malformed section";
                return false;
            }
            section = trim(line.substr(1, line.size() - 2));
            const std::string prefix = "camera.";
            if (section.rfind(prefix, 0) == 0) {
                auto id = section.substr(prefix.size());
                cfg.cameras[id].bodyId = id;
            } else if (section != "global") {
                error = path + ":" + std::to_string(lineNo) + ": unknown section [" + section + "]";
                return false;
            }
            continue;
        }
        auto eq = line.find('=');
        if (eq == std::string::npos || section.empty()) {
            error = path + ":" + std::to_string(lineNo) + ": expected key = value inside a section";
            return false;
        }
        auto key = lower(trim(line.substr(0, eq)));
        auto val = trim(line.substr(eq + 1));
        bool ok = section == "global" ? applyGlobal(cfg.global, key, val)
                                      : applyCamera(cfg.cameras[section.substr(7)], key, val);
        if (!ok) {
            error = path + ":" + std::to_string(lineNo) + ": invalid key or value '" + key + " = " + val + "'";
            return false;
        }
    }
    out = std::move(cfg);
    return true;
}

bool saveConfig(const std::string& path, const AppConfig& cfg, std::string& error) {
    std::ofstream f(path, std::ios::trunc);
    if (!f) {
        error = "Cannot write " + path;
        return false;
    }
    f << "# CanonHDR configuration. Times accept 1/125, 0.5, 30, 2m, 1m30s; 0 = unset.\n\n";
    f << "[global]\n";
    f << "sync = " << toString(cfg.global.sync) << "\n";
    f << "sets = " << cfg.global.sets << "\n";
    f << "set_delay_s = " << num(cfg.global.setDelaySeconds) << "\n";
    f << "battery_warn_pct = " << cfg.global.batteryWarnPercent << "\n";
    f << "battery_stop_pct = " << cfg.global.batteryStopPercent << "\n";
    f << "card_warn_sets = " << cfg.global.cardWarnSets << "\n";
    f << "temp_pause = " << (cfg.global.tempPause ? "true" : "false") << "\n";
    for (const auto& [id, c] : cfg.cameras) {
        f << "\n[camera." << id << "]\n";
        if (!c.name.empty()) f << "name = " << c.name << "\n";
        f << "role = " << toString(c.role) << "\n";
        f << "t_ref = " << num(c.refSeconds) << "\n";
        f << "iso_ref = " << num(c.refIso) << "\n";
        f << "shots = " << c.shots << "\n";
        f << "ev_step = " << num(c.evStep) << "\n";
        f << "order = " << toString(c.order) << "\n";
        f << "iso_policy = " << toString(c.isoPolicy) << "\n";
        f << "iso_min = " << num(c.isoMin) << "\n";
        f << "iso_max = " << num(c.isoMax) << "\n";
        f << "t_max = " << num(c.tMax) << "\n";
        f << "min_bulb_s = " << num(c.minBulbSeconds) << "\n";
        if (!c.explicitShots.empty()) f << "explicit = " << formatExplicitShots(c.explicitShots) << "\n";
        f << "dark_frame = " << (c.darkFrame ? "true" : "false") << "\n";
        f << "bulb_method = " << toString(c.bulbMethod) << "\n";
        f << "mlu = " << toString(c.mlu) << "\n";
        f << "mlu_settle_s = " << num(c.mluSettleSeconds) << "\n";
        f << "mlu_restore = " << (c.mluRestore ? "true" : "false") << "\n";
    }
    if (!f) {
        error = "Error while writing " + path;
        return false;
    }
    return true;
}

} // namespace hdr
