#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// SDK-independent conversion between EDSDK property codes and physical values.
namespace hdr {

constexpr std::uint32_t kTvBulb = 0x0C;
constexpr std::uint32_t kTvAuto = 0x04;
constexpr std::uint32_t kIsoAuto = 0x00;
constexpr std::uint32_t kInvalidCode = 0xFFFFFFFF;
// Low 16 bits of kEdsPropID_TempStatus (doc 5.2.90).
constexpr std::uint32_t kTempNormal = 0;
constexpr std::uint32_t kTempShootingProhibited = 4;

// Real exposure time encoded by a Tv code (APEX, e.g. "30s" = 32 s); nullopt for Bulb/Auto/unknown.
std::optional<double> tvSeconds(std::uint32_t code);
std::string tvLabel(std::uint32_t code);
std::vector<std::uint32_t> allTvCodes();

std::optional<double> isoValue(std::uint32_t code);
std::string isoLabel(std::uint32_t code);
std::vector<std::uint32_t> allIsoCodes();

std::string avLabel(std::uint32_t code);

std::string aeModeLabel(std::uint32_t mode);
std::string driveModeLabel(std::uint32_t mode);
std::string tempStatusLabel(std::uint32_t status);
// Battery level 0..100 %; 0xFFFFFFFF means AC power (or unavailable).
std::string batteryLabel(std::uint32_t level);

// Nearest code by log2 distance; candidates may contain invalid/auto codes which are skipped.
std::optional<std::uint32_t> nearestTvCode(double seconds, const std::vector<std::uint32_t>& candidates);
std::optional<std::uint32_t> nearestIsoCode(double iso, const std::vector<std::uint32_t>& candidates);

std::string formatSeconds(double seconds);
std::string formatIso(double iso);

// Parses "1/125", "0.5", "30", "30s", "2m", "1m30s", "1h". Returns nullopt on error.
std::optional<double> parseDuration(const std::string& text);

struct ImageQualityInfo {
    bool known = false;
    bool rawOnly = false;
    bool hasJpegOrHeif = false;
    int filesPerShot = 1;
    std::string description;
};

ImageQualityInfo decodeImageQuality(std::uint32_t value);

} // namespace hdr
