#pragma once

#include "EDSDK.h"

#include <optional>
#include <set>
#include <string>
#include <vector>

namespace hdr {

constexpr EdsUInt32 kUnknown = 0xFFFFFFFF;

struct CameraEvents {
    int filesCreated = 0;
    std::vector<std::string> files;
    bool captureError = false;
    EdsUInt32 captureErrorCode = 0;
    bool shutdown = false;
    bool willShutDown = false;
};

// One EDSDK camera session. All methods must be called from the thread that called open().
class Camera {
public:
    explicit Camera(EdsCameraRef ref); // takes ownership of one reference
    ~Camera();
    Camera(const Camera&) = delete;
    Camera& operator=(const Camera&) = delete;

    EdsError open();
    void close();
    bool isOpen() const { return open_; }

    const std::string& productName() const { return productName_; }
    const std::string& bodyId() const { return bodyId_; }
    std::string label() const;

    void refresh();
    void processPendingEvents();
    // Re-reads battery, free shots and temperature (events for these are not guaranteed on every body).
    void pollStatus();

    EdsError getU32(EdsPropertyID id, EdsUInt32& out);
    EdsError setU32(EdsPropertyID id, EdsUInt32 value);
    // Retries EDS_ERR_DEVICE_BUSY while pumping events; use only when no other camera is exposing.
    EdsError setU32Blocking(EdsPropertyID id, EdsUInt32 value, int timeoutMs = 5000);
    EdsError commandBlocking(EdsCameraCommand cmd, EdsInt32 param, int timeoutMs = 5000);

    EdsError sendCommand(EdsCameraCommand cmd, EdsInt32 param);
    EdsError statusCommand(EdsCameraStatusCommand cmd, EdsInt32 param = 0);
    EdsError pressShutterFully();
    EdsError releaseShutter();
    EdsError extendShutDownTimer();

    CameraEvents& events() { return events_; }
    void resetShotEvents();

    // Cached property values (kUnknown if unavailable).
    EdsUInt32 aeMode = kUnknown;
    EdsUInt32 tv = kUnknown;
    EdsUInt32 av = kUnknown;
    EdsUInt32 iso = kUnknown;
    EdsUInt32 imageQuality = kUnknown;
    EdsUInt32 driveMode = kUnknown;
    EdsUInt32 bracket = kUnknown;
    EdsUInt32 availableShots = kUnknown;
    EdsUInt32 battery = kUnknown;
    EdsUInt32 mluSetting = kUnknown;
    EdsUInt32 mluState = kUnknown;
    EdsUInt32 tempStatus = kUnknown;
    std::optional<EdsUInt32> noiseReduction;
    bool mluSupported = false;
    bool tempSupported = false;
    std::vector<EdsUInt32> settableTv, settableAv, settableIso;

private:
    static EdsError EDSCALLBACK onObjectEvent(EdsObjectEvent event, EdsBaseRef ref, EdsVoid* ctx);
    static EdsError EDSCALLBACK onPropertyEvent(EdsPropertyEvent event, EdsPropertyID id, EdsUInt32 param,
                                                EdsVoid* ctx);
    static EdsError EDSCALLBACK onStateEvent(EdsStateEvent event, EdsUInt32 data, EdsVoid* ctx);

    std::string getString(EdsPropertyID id);
    std::vector<EdsUInt32> getSettable(EdsPropertyID id);
    void readProperty(EdsPropertyID id);

    EdsCameraRef ref_ = nullptr;
    bool open_ = false;
    std::string productName_;
    std::string bodyId_;
    std::set<EdsPropertyID> pendingProps_;
    std::set<EdsPropertyID> pendingDescs_;
    CameraEvents events_;
};

} // namespace hdr
