#include "PropertyTables.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <limits>

namespace hdr {
namespace {

struct CodeLabel {
    std::uint32_t code;
    const char* label;
};

const CodeLabel kTvTable[] = {
    {0x10, "30s"},    {0x13, "25s"},    {0x14, "20s"},    {0x15, "20s"},    {0x18, "15s"},
    {0x1B, "13s"},    {0x1C, "10s"},    {0x1D, "10s"},    {0x20, "8s"},     {0x23, "6s"},
    {0x24, "6s"},     {0x25, "5s"},     {0x28, "4s"},     {0x2B, "3.2s"},   {0x2C, "3s"},
    {0x2D, "2.5s"},   {0x30, "2s"},     {0x33, "1.6s"},   {0x34, "1.5s"},   {0x35, "1.3s"},
    {0x38, "1s"},     {0x3B, "0.8s"},   {0x3C, "0.7s"},   {0x3D, "0.6s"},   {0x40, "0.5s"},
    {0x43, "0.4s"},   {0x44, "0.3s"},   {0x45, "0.3s"},   {0x48, "1/4"},    {0x4B, "1/5"},
    {0x4C, "1/6"},    {0x4D, "1/6"},    {0x50, "1/8"},    {0x53, "1/10"},   {0x54, "1/10"},
    {0x55, "1/13"},   {0x58, "1/15"},   {0x5B, "1/20"},   {0x5C, "1/20"},   {0x5D, "1/25"},
    {0x60, "1/30"},   {0x63, "1/40"},   {0x64, "1/45"},   {0x65, "1/50"},   {0x68, "1/60"},
    {0x6B, "1/80"},   {0x6C, "1/90"},   {0x6D, "1/100"},  {0x70, "1/125"},  {0x73, "1/160"},
    {0x74, "1/180"},  {0x75, "1/200"},  {0x78, "1/250"},  {0x7B, "1/320"},  {0x7C, "1/350"},
    {0x7D, "1/400"},  {0x80, "1/500"},  {0x83, "1/640"},  {0x84, "1/750"},  {0x85, "1/800"},
    {0x88, "1/1000"}, {0x8B, "1/1250"}, {0x8C, "1/1500"}, {0x8D, "1/1600"}, {0x90, "1/2000"},
    {0x93, "1/2500"}, {0x94, "1/3000"}, {0x95, "1/3200"}, {0x98, "1/4000"}, {0x9B, "1/5000"},
    {0x9C, "1/6000"}, {0x9D, "1/6400"}, {0xA0, "1/8000"}, {0xA3, "1/10000"}, {0xA4, "1/12000"},
    {0xA5, "1/12800"}, {0xA8, "1/16000"}, {0xAB, "1/20000"}, {0xAC, "1/24000"}, {0xAD, "1/25600"},
    {0xB0, "1/32000"}, {0xB3, "1/40000"}, {0xB4, "1/48000"}, {0xB5, "1/51200"}, {0xB8, "1/64000"},
};

const CodeLabel kIsoTable[] = {
    {0x28, "6"},      {0x30, "12"},     {0x38, "25"},     {0x40, "50"},     {0x48, "100"},
    {0x4B, "125"},    {0x4D, "160"},    {0x50, "200"},    {0x53, "250"},    {0x55, "320"},
    {0x58, "400"},    {0x5B, "500"},    {0x5D, "640"},    {0x60, "800"},    {0x63, "1000"},
    {0x65, "1250"},   {0x68, "1600"},   {0x6B, "2000"},   {0x6D, "2500"},   {0x70, "3200"},
    {0x73, "4000"},   {0x75, "5000"},   {0x78, "6400"},   {0x7B, "8000"},   {0x7D, "10000"},
    {0x80, "12800"},  {0x83, "16000"},  {0x85, "20000"},  {0x88, "25600"},  {0x8B, "32000"},
    {0x8D, "40000"},  {0x90, "51200"},  {0x93, "64000"},  {0x95, "80000"},  {0x98, "102400"},
    {0xA0, "204800"}, {0xA8, "409600"}, {0xB0, "819200"},
};

const CodeLabel kAvTable[] = {
    {0x08, "1.0"}, {0x0B, "1.1"}, {0x0C, "1.2"}, {0x0D, "1.2"}, {0x10, "1.4"}, {0x13, "1.6"},
    {0x14, "1.8"}, {0x15, "1.8"}, {0x18, "2.0"}, {0x1B, "2.2"}, {0x1C, "2.5"}, {0x1D, "2.5"},
    {0x20, "2.8"}, {0x23, "3.2"}, {0x85, "3.4"}, {0x24, "3.5"}, {0x25, "3.5"}, {0x28, "4.0"},
    {0x2B, "4.5"}, {0x2C, "4.5"}, {0x2D, "5.0"}, {0x30, "5.6"}, {0x33, "6.3"}, {0x34, "6.7"},
    {0x35, "7.1"}, {0x38, "8.0"}, {0x3B, "9.0"}, {0x3C, "9.5"}, {0x3D, "10"},  {0x40, "11"},
    {0x43, "13"},  {0x44, "13"},  {0x45, "14"},  {0x48, "16"},  {0x4B, "18"},  {0x4C, "19"},
    {0x4D, "20"},  {0x50, "22"},  {0x53, "25"},  {0x54, "27"},  {0x55, "29"},  {0x58, "32"},
    {0x5B, "36"},  {0x5C, "38"},  {0x5D, "40"},  {0x60, "45"},  {0x63, "51"},  {0x64, "54"},
    {0x65, "57"},  {0x68, "64"},  {0x6B, "72"},  {0x6C, "76"},  {0x6D, "80"},  {0x70, "91"},
};

template <std::size_t N>
const char* findLabel(const CodeLabel (&table)[N], std::uint32_t code) {
    for (const auto& e : table) {
        if (e.code == code) return e.label;
    }
    return nullptr;
}

// Canon codes are 1/8-EV units; sub-step 3/4/5 mean 1/3, 1/2, 2/3 stop.
double codeEv(std::uint32_t code) {
    static const double frac[8] = {0.0, 1.0 / 8, 2.0 / 8, 1.0 / 3, 0.5, 2.0 / 3, 6.0 / 8, 7.0 / 8};
    return static_cast<double>(code >> 3) + frac[code & 7];
}

std::string hexCode(std::uint32_t code) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%X", code);
    return buf;
}

template <typename ValueFn>
std::optional<std::uint32_t> nearestCode(double value, const std::vector<std::uint32_t>& candidates,
                                         ValueFn fn) {
    if (!(value > 0)) return std::nullopt;
    std::optional<std::uint32_t> best;
    double bestDist = std::numeric_limits<double>::max();
    for (auto c : candidates) {
        auto v = fn(c);
        if (!v) continue;
        double d = std::fabs(std::log2(*v / value));
        if (d < bestDist - 1e-9) {
            bestDist = d;
            best = c;
        }
    }
    return best;
}

} // namespace

std::optional<double> tvSeconds(std::uint32_t code) {
    if (!findLabel(kTvTable, code)) return std::nullopt;
    return std::pow(2.0, 7.0 - codeEv(code));
}

std::string tvLabel(std::uint32_t code) {
    if (code == kTvBulb) return "Bulb";
    if (code == kTvAuto) return "Auto";
    if (auto l = findLabel(kTvTable, code)) return l;
    return "unknown(" + hexCode(code) + ")";
}

std::vector<std::uint32_t> allTvCodes() {
    std::vector<std::uint32_t> v;
    for (const auto& e : kTvTable) v.push_back(e.code);
    return v;
}

std::optional<double> isoValue(std::uint32_t code) {
    if (!findLabel(kIsoTable, code)) return std::nullopt;
    return 100.0 * std::pow(2.0, codeEv(code) - 9.0);
}

std::string isoLabel(std::uint32_t code) {
    if (code == kIsoAuto) return "Auto";
    if (auto l = findLabel(kIsoTable, code)) return l;
    return "unknown(" + hexCode(code) + ")";
}

std::vector<std::uint32_t> allIsoCodes() {
    std::vector<std::uint32_t> v;
    for (const auto& e : kIsoTable) v.push_back(e.code);
    return v;
}

std::string avLabel(std::uint32_t code) {
    if (auto l = findLabel(kAvTable, code)) return std::string("f/") + l;
    if (code == 0x00 || code == kInvalidCode) return "n/a";
    return "unknown(" + hexCode(code) + ")";
}

std::string aeModeLabel(std::uint32_t mode) {
    switch (mode) {
    case 0x00: return "Program AE (P)";
    case 0x01: return "Shutter priority (Tv)";
    case 0x02: return "Aperture priority (Av)";
    case 0x03: return "Manual (M)";
    case 0x04: return "Bulb (B)";
    case 0x05: return "A-DEP";
    case 0x06: return "DEP";
    case 0x07: return "Custom (C1)";
    case 0x09: return "Auto";
    case 0x10: return "Custom (C2)";
    case 0x11: return "Custom (C3)";
    case 0x13: return "Creative Auto";
    case 0x14: return "Movie";
    case 0x16: return "Scene Intelligent Auto";
    case 0x37: return "Flexible-priority AE (Fv)";
    case kInvalidCode: return "n/a";
    default: return "other(" + hexCode(mode) + ")";
    }
}

std::string driveModeLabel(std::uint32_t mode) {
    switch (mode) {
    case 0x00: return "Single";
    case 0x01: return "Continuous";
    case 0x04: return "High speed continuous";
    case 0x05: return "Low speed continuous";
    case 0x06: return "Single silent";
    case 0x07: return "Self-timer continuous";
    case 0x10: return "Self-timer 10 s";
    case 0x11: return "Self-timer 2 s";
    case 0x13: return "Silent single";
    case kInvalidCode: return "n/a";
    default: return "other(" + hexCode(mode) + ")";
    }
}

std::string tempStatusLabel(std::uint32_t status) {
    if (status == kInvalidCode) return "n/a";
    std::string s;
    switch (status & 0xFFFF) {
    case 0: s = "Normal"; break;
    case 1: s = "Warning (camera is getting hot)"; break;
    case 2: s = "Reduced frame rate"; break;
    case 3: s = "Live view prohibited"; break;
    case 4: s = "Shooting prohibited"; break;
    case 5: s = "Still image quality may degrade"; break;
    default: s = "unknown(" + hexCode(status & 0xFFFF) + ")"; break;
    }
    if ((status >> 16) == 0x0002) s += ", movie recording restricted";
    return s;
}

std::string batteryLabel(std::uint32_t level) {
    return level <= 100 ? std::to_string(level) + " %" : "AC / n/a";
}

std::optional<std::uint32_t> nearestTvCode(double seconds, const std::vector<std::uint32_t>& candidates) {
    return nearestCode(seconds, candidates, tvSeconds);
}

std::optional<std::uint32_t> nearestIsoCode(double iso, const std::vector<std::uint32_t>& candidates) {
    return nearestCode(iso, candidates, isoValue);
}

std::string formatSeconds(double s) {
    char buf[64];
    if (!(s > 0)) return "-";
    if (s < 0.3) {
        std::snprintf(buf, sizeof(buf), "1/%.0f", 1.0 / s);
    } else if (s < 10) {
        std::snprintf(buf, sizeof(buf), "%.2fs", s);
    } else if (s < 60) {
        std::snprintf(buf, sizeof(buf), "%.1fs", s);
    } else if (s < 3600) {
        int m = static_cast<int>(s / 60);
        std::snprintf(buf, sizeof(buf), "%dm%04.1fs", m, s - 60.0 * m);
    } else {
        int h = static_cast<int>(s / 3600);
        int m = static_cast<int>((s - 3600.0 * h) / 60);
        std::snprintf(buf, sizeof(buf), "%dh%02dm%02.0fs", h, m, s - 3600.0 * h - 60.0 * m);
    }
    return buf;
}

std::string formatIso(double iso) {
    if (auto c = nearestIsoCode(iso, allIsoCodes())) return isoLabel(*c);
    return "?";
}

std::optional<double> parseDuration(const std::string& input) {
    std::string t;
    for (char ch : input) {
        if (!std::isspace(static_cast<unsigned char>(ch))) t += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    if (t.empty()) return std::nullopt;

    auto slash = t.find('/');
    if (slash != std::string::npos) {
        try {
            std::size_t p1 = 0, p2 = 0;
            double num = std::stod(t.substr(0, slash), &p1);
            std::string rest = t.substr(slash + 1);
            if (!rest.empty() && rest.back() == 's') rest.pop_back();
            double den = std::stod(rest, &p2);
            if (p1 != slash || p2 != rest.size() || num <= 0 || den <= 0) return std::nullopt;
            return num / den;
        } catch (...) {
            return std::nullopt;
        }
    }

    double total = 0;
    std::size_t pos = 0;
    bool any = false;
    while (pos < t.size()) {
        std::size_t used = 0;
        double v = 0;
        try {
            v = std::stod(t.substr(pos), &used);
        } catch (...) {
            return std::nullopt;
        }
        if (v < 0) return std::nullopt;
        pos += used;
        double mult = 1;
        if (pos < t.size()) {
            char u = t[pos];
            if (u == 'h') mult = 3600;
            else if (u == 'm') mult = 60;
            else if (u == 's') mult = 1;
            else return std::nullopt;
            ++pos;
        } else if (any) {
            return std::nullopt; // trailing unit-less number after units, e.g. "1m30"
        }
        total += v * mult;
        any = true;
    }
    if (!any || !(total > 0)) return std::nullopt;
    return total;
}

ImageQualityInfo decodeImageQuality(std::uint32_t value) {
    ImageQualityInfo info;
    if (value == kInvalidCode) {
        info.description = "unknown";
        return info;
    }
    const std::uint32_t mainSize = (value >> 24) & 0xFF;
    const std::uint32_t mainType = (value >> 20) & 0xF;
    const std::uint32_t subSize = (value >> 8) & 0xF;
    const std::uint32_t subType = (value >> 4) & 0xF;

    auto typeName = [](std::uint32_t t) -> std::string {
        switch (t) {
        case 1: return "JPEG";
        case 2: return "CRW";
        case 4: return "RAW";
        case 6: return "CR2";
        case 8: return "HEIF";
        default: return "?";
        }
    };
    auto sizeName = [](std::uint32_t s) -> std::string {
        switch (s) {
        case 0: return "L";
        case 1: return "M";
        case 2: return "S";
        case 5: return "M1";
        case 6: return "M2";
        case 14: return "S1";
        case 15: return "S2";
        case 16: return "S3";
        default: return "";
        }
    };
    auto isRaw = [](std::uint32_t t) { return t == 2 || t == 4 || t == 6; };

    if (mainType == 0) {
        info.description = "unknown";
        return info;
    }
    info.known = true;
    const bool hasSecondary = subType != 0;
    info.filesPerShot = hasSecondary ? 2 : 1;
    info.rawOnly = isRaw(mainType) && !hasSecondary;
    info.hasJpegOrHeif = !isRaw(mainType) || (hasSecondary && !isRaw(subType));

    info.description = typeName(mainType);
    std::string ms = sizeName(mainSize);
    if (!ms.empty() && !isRaw(mainType)) info.description += " " + ms;
    if (hasSecondary) {
        info.description += " + " + typeName(subType);
        std::string ss = sizeName(subSize);
        if (!ss.empty()) info.description += " " + ss;
    }
    return info;
}

} // namespace hdr
