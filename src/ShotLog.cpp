#include "ShotLog.h"

#include <chrono>
#include <cstdio>
#include <ctime>

namespace hdr {
namespace {

std::string csvEscape(const std::string& s) {
    if (s.find_first_of(",\"\n") == std::string::npos) return s;
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += '"';
        out += c;
    }
    return out + "\"";
}

std::string num(double v, const char* fmt = "%.6g") {
    char buf[64];
    std::snprintf(buf, sizeof(buf), fmt, v);
    return buf;
}

} // namespace

std::string localTimestamp(bool forFileName) {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[64];
    std::strftime(buf, sizeof(buf), forFileName ? "%Y%m%d_%H%M%S" : "%Y-%m-%d %H:%M:%S", &tm);
    return buf;
}

bool ShotLog::open(const std::string& directory) {
    path_ = directory.empty() ? "" : directory + "/";
    path_ += "canonhdr_" + localTimestamp(true) + ".csv";
    out_.open(path_, std::ios::trunc);
    if (!out_) return false;
    out_ << "timestamp,camera,body_id,set,shot,strategy,planned_s,actual_s,iso,av,target_ev,ev_error,"
            "mlu,settle_s,dark_frame,battery,temperature,files,status\n";
    out_.flush();
    return true;
}

void ShotLog::write(const ShotRecord& r) {
    if (!out_) return;
    std::string files;
    for (const auto& f : r.files) files += (files.empty() ? "" : ";") + f;
    out_ << localTimestamp(false) << ',' << csvEscape(r.camera) << ',' << csvEscape(r.bodyId) << ',' << r.set << ','
         << r.shot << ',' << r.strategy << ',' << num(r.plannedSeconds) << ',' << num(r.actualSeconds) << ','
         << r.iso << ',' << csvEscape(r.av) << ',' << num(r.targetEv, "%.3f") << ',' << num(r.evError, "%.3f")
         << ',' << r.mlu << ',' << num(r.settleSeconds) << ',' << (r.darkFrame ? 1 : 0) << ',' << csvEscape(r.battery)
         << ',' << csvEscape(r.temperature) << ',' << csvEscape(files)
         << ',' << csvEscape(r.status) << '\n';
    out_.flush();
}

} // namespace hdr
