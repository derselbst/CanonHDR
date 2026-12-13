#pragma once

#include "EDSDK.h"

#include <memory>
#include <string>
#include <vector>

namespace hdr {

class Camera;

// Owns EDSDK (and COM on Windows) for the lifetime of the program; must outlive all Camera objects.
class Sdk {
public:
    Sdk();
    ~Sdk();
    Sdk(const Sdk&) = delete;
    Sdk& operator=(const Sdk&) = delete;

    bool ok() const { return ok_; }
    EdsError error() const { return error_; }

    // Console apps must poll for camera events from the thread that opened the sessions.
    static void pumpEvents();

    std::vector<std::unique_ptr<Camera>> enumerateCameras(std::string& error);

private:
    bool ok_ = false;
    bool comInitialized_ = false;
    EdsError error_ = EDS_ERR_OK;
};

std::string edsErrorString(EdsError err);

} // namespace hdr
