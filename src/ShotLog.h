#pragma once

#include <fstream>
#include <string>
#include <vector>

namespace hdr {

struct ShotRecord {
    std::string camera;
    std::string bodyId;
    int set = 0;
    int shot = 0;
    std::string strategy;
    double plannedSeconds = 0;
    double actualSeconds = 0;
    std::string iso;
    std::string av;
    double targetEv = 0;
    double evError = 0;
    std::string mlu;
    double settleSeconds = 0;
    bool darkFrame = false;
    std::string battery;
    std::string temperature;
    std::vector<std::string> files;
    std::string status;
};

// Per-session CSV with the exact exposure of every shot (for HDR merging).
class ShotLog {
public:
    bool open(const std::string& directory);
    const std::string& path() const { return path_; }
    void write(const ShotRecord& r);

private:
    std::ofstream out_;
    std::string path_;
};

std::string localTimestamp(bool forFileName);

} // namespace hdr
