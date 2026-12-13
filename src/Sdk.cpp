#include "Sdk.h"

#include "Camera.h"

#include <chrono>
#include <cstdio>
#include <thread>

#ifdef _WIN32
#include <objbase.h>
#include <timeapi.h>
#endif

namespace hdr {

Sdk::Sdk() {
#ifdef _WIN32
    comInitialized_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    timeBeginPeriod(1); // 1 ms sleep granularity for bulb timing
#endif
    error_ = EdsInitializeSDK();
    ok_ = error_ == EDS_ERR_OK;
    if (ok_) {
        // Give the SDK time to detect connected cameras (as in Canon's samples).
        for (int i = 0; i < 20; ++i) {
            pumpEvents();
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }
}

Sdk::~Sdk() {
    if (ok_) EdsTerminateSDK();
#ifdef _WIN32
    timeEndPeriod(1);
    if (comInitialized_) CoUninitialize();
#endif
}

void Sdk::pumpEvents() {
    EdsGetEvent();
}

std::vector<std::unique_ptr<Camera>> Sdk::enumerateCameras(std::string& error) {
    std::vector<std::unique_ptr<Camera>> cameras;
    EdsCameraListRef list = nullptr;
    EdsError err = EdsGetCameraList(&list);
    if (err != EDS_ERR_OK) {
        error = "EdsGetCameraList failed: " + edsErrorString(err);
        return cameras;
    }
    EdsUInt32 count = 0;
    err = EdsGetChildCount(list, &count);
    if (err != EDS_ERR_OK) {
        error = "EdsGetChildCount failed: " + edsErrorString(err);
    }
    for (EdsUInt32 i = 0; err == EDS_ERR_OK && i < count; ++i) {
        EdsCameraRef ref = nullptr;
        EdsError e = EdsGetChildAtIndex(list, static_cast<EdsInt32>(i), &ref);
        if (e == EDS_ERR_OK && ref) {
            cameras.push_back(std::make_unique<Camera>(ref));
        }
    }
    EdsRelease(list);
    return cameras;
}

std::string edsErrorString(EdsError err) {
    switch (err) {
    case EDS_ERR_OK: return "OK";
    case EDS_ERR_INTERNAL_ERROR: return "EDS_ERR_INTERNAL_ERROR";
    case EDS_ERR_NOT_SUPPORTED: return "EDS_ERR_NOT_SUPPORTED";
    case EDS_ERR_INVALID_PARAMETER: return "EDS_ERR_INVALID_PARAMETER";
    case EDS_ERR_INVALID_HANDLE: return "EDS_ERR_INVALID_HANDLE";
    case EDS_ERR_PROPERTIES_UNAVAILABLE: return "EDS_ERR_PROPERTIES_UNAVAILABLE";
    case EDS_ERR_DEVICE_NOT_FOUND: return "EDS_ERR_DEVICE_NOT_FOUND";
    case EDS_ERR_DEVICE_BUSY: return "EDS_ERR_DEVICE_BUSY";
    case EDS_ERR_DEVICE_INVALID: return "EDS_ERR_DEVICE_INVALID";
    case EDS_ERR_DEVICE_NO_DISK: return "EDS_ERR_DEVICE_NO_DISK";
    case EDS_ERR_DEVICE_DISK_ERROR: return "EDS_ERR_DEVICE_DISK_ERROR";
    case EDS_ERR_COMM_DISCONNECTED: return "EDS_ERR_COMM_DISCONNECTED";
    case EDS_ERR_COMM_PORT_IS_IN_USE: return "EDS_ERR_COMM_PORT_IS_IN_USE";
    case EDS_ERR_SESSION_NOT_OPEN: return "EDS_ERR_SESSION_NOT_OPEN";
    case EDS_ERR_DEVICEPROP_NOT_SUPPORTED: return "EDS_ERR_DEVICEPROP_NOT_SUPPORTED";
    case EDS_ERR_INVALID_DEVICEPROP_VALUE: return "EDS_ERR_INVALID_DEVICEPROP_VALUE";
    case EDS_ERR_OPERATION_REFUSED: return "EDS_ERR_OPERATION_REFUSED";
    case EDS_ERR_TAKE_PICTURE_AF_NG: return "EDS_ERR_TAKE_PICTURE_AF_NG";
    case EDS_ERR_TAKE_PICTURE_NO_CARD_NG: return "EDS_ERR_TAKE_PICTURE_NO_CARD_NG";
    case EDS_ERR_TAKE_PICTURE_CARD_NG: return "EDS_ERR_TAKE_PICTURE_CARD_NG";
    case EDS_ERR_TAKE_PICTURE_CARD_PROTECT_NG: return "EDS_ERR_TAKE_PICTURE_CARD_PROTECT_NG";
    case EDS_ERR_TAKE_PICTURE_MIRROR_UP_NG: return "EDS_ERR_TAKE_PICTURE_MIRROR_UP_NG";
    default: {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "0x%08lX", static_cast<unsigned long>(err));
        return buf;
    }
    }
}

} // namespace hdr
