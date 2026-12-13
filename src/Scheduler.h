#pragma once

#include "Camera.h"
#include "Config.h"
#include "ExposurePlan.h"
#include "ShotLog.h"

#include <vector>

namespace hdr {

struct CameraJob {
    Camera* camera = nullptr;
    CameraConfig config;
    Strategy strategy = Strategy::BulbOnly;
    Plan plan;
    int filesPerShot = 1;
};

// Drives all cameras from one thread: per-camera state machines plus EDSDK event pumping.
class Scheduler {
public:
    struct Runner;

    Scheduler(std::vector<CameraJob> jobs, GlobalConfig global, ShotLog& log);
    // Returns when all cameras finished or a stop was requested; always ends exposures and restores settings.
    void run();

private:
    std::vector<CameraJob> jobs_;
    GlobalConfig global_;
    ShotLog& log_;
};

} // namespace hdr
