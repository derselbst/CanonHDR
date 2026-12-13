#include "Camera.h"

#include "Sdk.h"

#include <chrono>
#include <thread>

namespace hdr {
namespace {

// Pre-session "enable" keys from the EDSDK reference (chapters 6.8, 6.11) for limited properties.
constexpr EdsPropertyID kEnableLimitedProperty = 0x01000000;
constexpr EdsInt32 kEnableMirrorUpSetting = 0x517F095D;
constexpr EdsInt32 kEnableMirrorLockUpState = 0x00E13499;
constexpr EdsInt32 kEnableTempStatus = 0x14840DF1;

template <typename Fn>
EdsError retryBusy(Fn fn, int timeoutMs) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    for (;;) {
        EdsError err = fn();
        if (err != EDS_ERR_DEVICE_BUSY || std::chrono::steady_clock::now() >= deadline) return err;
        Sdk::pumpEvents();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

} // namespace

Camera::Camera(EdsCameraRef ref) : ref_(ref) {
    EdsDeviceInfo info{};
    if (EdsGetDeviceInfo(ref_, &info) == EDS_ERR_OK) productName_ = info.szDeviceDescription;
}

Camera::~Camera() {
    close();
    if (ref_) EdsRelease(ref_);
}

std::string Camera::label() const {
    std::string l = productName_.empty() ? "Camera" : productName_;
    if (!bodyId_.empty()) l += " [" + bodyId_ + "]";
    return l;
}

EdsError Camera::open() {
    if (open_) return EDS_ERR_OK;

    EdsUInt32 id = kEdsPropID_MirrorUpSetting;
    EdsSetPropertyData(ref_, kEnableLimitedProperty, kEnableMirrorUpSetting, sizeof(id), &id);
    id = kEdsPropID_MirrorLockUpState;
    EdsSetPropertyData(ref_, kEnableLimitedProperty, kEnableMirrorLockUpState, sizeof(id), &id);
    id = kEdsPropID_TempStatus;
    EdsSetPropertyData(ref_, kEnableLimitedProperty, kEnableTempStatus, sizeof(id), &id);

    EdsSetObjectEventHandler(ref_, kEdsObjectEvent_All, &Camera::onObjectEvent, this);
    EdsSetPropertyEventHandler(ref_, kEdsPropertyEvent_All, &Camera::onPropertyEvent, this);
    EdsSetCameraStateEventHandler(ref_, kEdsStateEvent_All, &Camera::onStateEvent, this);

    EdsError err = EdsOpenSession(ref_);
    if (err != EDS_ERR_OK) return err;
    open_ = true;

    err = setU32Blocking(kEdsPropID_SaveTo, kEdsSaveTo_Camera);
    refresh();
    return err;
}

void Camera::close() {
    if (!open_) return;
    EdsSetObjectEventHandler(ref_, kEdsObjectEvent_All, nullptr, nullptr);
    EdsSetPropertyEventHandler(ref_, kEdsPropertyEvent_All, nullptr, nullptr);
    EdsSetCameraStateEventHandler(ref_, kEdsStateEvent_All, nullptr, nullptr);
    EdsCloseSession(ref_);
    open_ = false;
}

std::string Camera::getString(EdsPropertyID id) {
    EdsDataType type{};
    EdsUInt32 size = 0;
    if (EdsGetPropertySize(ref_, id, 0, &type, &size) != EDS_ERR_OK || size == 0) return {};
    std::string buf(size, '\0');
    if (EdsGetPropertyData(ref_, id, 0, size, buf.data()) != EDS_ERR_OK) return {};
    buf.resize(std::char_traits<char>::length(buf.c_str()));
    return buf;
}

std::vector<EdsUInt32> Camera::getSettable(EdsPropertyID id) {
    EdsPropertyDesc desc{};
    std::vector<EdsUInt32> out;
    if (EdsGetPropertyDesc(ref_, id, &desc) != EDS_ERR_OK) return out;
    for (EdsInt32 i = 0; i < desc.numElements && i < 128; ++i) out.push_back(static_cast<EdsUInt32>(desc.propDesc[i]));
    return out;
}

EdsError Camera::getU32(EdsPropertyID id, EdsUInt32& out) {
    EdsUInt32 v = 0;
    EdsError err = EdsGetPropertyData(ref_, id, 0, sizeof(v), &v);
    if (err == EDS_ERR_OK) out = v;
    return err;
}

void Camera::readProperty(EdsPropertyID id) {
    auto read = [&](EdsUInt32& field) {
        EdsUInt32 v = kUnknown;
        field = getU32(id, v) == EDS_ERR_OK ? v : kUnknown;
    };
    switch (id) {
    case kEdsPropID_AEMode: read(aeMode); break;
    case kEdsPropID_Tv: read(tv); break;
    case kEdsPropID_Av: read(av); break;
    case kEdsPropID_ISOSpeed: read(iso); break;
    case kEdsPropID_ImageQuality: read(imageQuality); break;
    case kEdsPropID_DriveMode: read(driveMode); break;
    case kEdsPropID_Bracket: read(bracket); break;
    case kEdsPropID_AvailableShots: read(availableShots); break;
    case kEdsPropID_BatteryLevel: read(battery); break;
    case kEdsPropID_MirrorUpSetting: read(mluSetting); break;
    case kEdsPropID_MirrorLockUpState: read(mluState); break;
    case kEdsPropID_TempStatus: read(tempStatus); break;
    default: break;
    }
}

void Camera::refresh() {
    if (auto name = getString(kEdsPropID_ProductName); !name.empty()) productName_ = name;
    bodyId_ = getString(kEdsPropID_BodyIDEx);

    for (EdsPropertyID id : {kEdsPropID_AEMode, kEdsPropID_Tv, kEdsPropID_Av, kEdsPropID_ISOSpeed,
                             kEdsPropID_ImageQuality, kEdsPropID_DriveMode, kEdsPropID_Bracket,
                             kEdsPropID_AvailableShots, kEdsPropID_BatteryLevel, kEdsPropID_MirrorUpSetting,
                             kEdsPropID_MirrorLockUpState, kEdsPropID_TempStatus}) {
        readProperty(id);
    }
    mluSupported = mluSetting != kUnknown;
    tempSupported = tempStatus != kUnknown;

    // Officially an image-only property; some bodies answer for the camera too.
    EdsUInt32 nr = 0;
    if (getU32(kEdsPropID_NoiseReduction, nr) == EDS_ERR_OK && nr != kUnknown) noiseReduction = nr;
    else noiseReduction.reset();

    settableTv = getSettable(kEdsPropID_Tv);
    settableAv = getSettable(kEdsPropID_Av);
    settableIso = getSettable(kEdsPropID_ISOSpeed);
    pendingProps_.clear();
    pendingDescs_.clear();
}

void Camera::processPendingEvents() {
    if (pendingProps_.count(0x0000FFFF)) {
        pendingProps_.clear();
        for (EdsPropertyID id : {kEdsPropID_AEMode, kEdsPropID_Tv, kEdsPropID_Av, kEdsPropID_ISOSpeed,
                                 kEdsPropID_ImageQuality, kEdsPropID_AvailableShots, kEdsPropID_MirrorUpSetting,
                                 kEdsPropID_MirrorLockUpState, kEdsPropID_BatteryLevel, kEdsPropID_TempStatus}) {
            readProperty(id);
        }
    }
    for (auto id : pendingProps_) readProperty(id);
    pendingProps_.clear();

    for (auto id : pendingDescs_) {
        if (id == kEdsPropID_Tv) settableTv = getSettable(id);
        else if (id == kEdsPropID_Av) settableAv = getSettable(id);
        else if (id == kEdsPropID_ISOSpeed) settableIso = getSettable(id);
    }
    pendingDescs_.clear();
}

void Camera::pollStatus() {
    readProperty(kEdsPropID_BatteryLevel);
    readProperty(kEdsPropID_AvailableShots);
    if (tempSupported) readProperty(kEdsPropID_TempStatus);
}

EdsError Camera::setU32(EdsPropertyID id, EdsUInt32 value) {
    EdsError err = EdsSetPropertyData(ref_, id, 0, sizeof(value), &value);
    if (err == EDS_ERR_OK) {
        switch (id) {
        case kEdsPropID_Tv: tv = value; break;
        case kEdsPropID_Av: av = value; break;
        case kEdsPropID_ISOSpeed: iso = value; break;
        case kEdsPropID_MirrorUpSetting: mluSetting = value; break;
        default: break;
        }
    }
    return err;
}

EdsError Camera::setU32Blocking(EdsPropertyID id, EdsUInt32 value, int timeoutMs) {
    return retryBusy([&] { return setU32(id, value); }, timeoutMs);
}

EdsError Camera::commandBlocking(EdsCameraCommand cmd, EdsInt32 param, int timeoutMs) {
    return retryBusy([&] { return sendCommand(cmd, param); }, timeoutMs);
}

EdsError Camera::sendCommand(EdsCameraCommand cmd, EdsInt32 param) {
    return EdsSendCommand(ref_, cmd, param);
}

EdsError Camera::statusCommand(EdsCameraStatusCommand cmd, EdsInt32 param) {
    return EdsSendStatusCommand(ref_, cmd, param);
}

EdsError Camera::pressShutterFully() {
    return sendCommand(kEdsCameraCommand_PressShutterButton, kEdsCameraCommand_ShutterButton_Completely_NonAF);
}

EdsError Camera::releaseShutter() {
    return sendCommand(kEdsCameraCommand_PressShutterButton, kEdsCameraCommand_ShutterButton_OFF);
}

EdsError Camera::extendShutDownTimer() {
    return sendCommand(kEdsCameraCommand_ExtendShutDownTimer, 0);
}

void Camera::resetShotEvents() {
    events_.filesCreated = 0;
    events_.files.clear();
    events_.captureError = false;
    events_.captureErrorCode = 0;
}

EdsError EDSCALLBACK Camera::onObjectEvent(EdsObjectEvent event, EdsBaseRef ref, EdsVoid* ctx) {
    auto* self = static_cast<Camera*>(ctx);
    if (self && ref) {
        if (event == kEdsObjectEvent_DirItemCreated) {
            EdsDirectoryItemInfo info{};
            if (EdsGetDirectoryItemInfo(ref, &info) == EDS_ERR_OK && !info.isFolder) {
                ++self->events_.filesCreated;
                self->events_.files.emplace_back(info.szFileName);
            }
        } else if (event == kEdsObjectEvent_DirItemRequestTransfer ||
                   event == kEdsObjectEvent_DirItemRequestTransferDT) {
            // Images stay on the card; release the camera's transfer buffer.
            EdsDownloadCancel(ref);
        }
    }
    if (ref) EdsRelease(ref);
    return EDS_ERR_OK;
}

EdsError EDSCALLBACK Camera::onPropertyEvent(EdsPropertyEvent event, EdsPropertyID id, EdsUInt32, EdsVoid* ctx) {
    auto* self = static_cast<Camera*>(ctx);
    if (!self) return EDS_ERR_OK;
    if (event == kEdsPropertyEvent_PropertyChanged) self->pendingProps_.insert(id);
    else if (event == kEdsPropertyEvent_PropertyDescChanged) self->pendingDescs_.insert(id);
    return EDS_ERR_OK;
}

EdsError EDSCALLBACK Camera::onStateEvent(EdsStateEvent event, EdsUInt32 data, EdsVoid* ctx) {
    auto* self = static_cast<Camera*>(ctx);
    if (!self) return EDS_ERR_OK;
    switch (event) {
    case kEdsStateEvent_Shutdown: self->events_.shutdown = true; break;
    case kEdsStateEvent_WillSoonShutDown: self->events_.willShutDown = true; break;
    case kEdsStateEvent_CaptureError:
        self->events_.captureError = true;
        self->events_.captureErrorCode = data;
        break;
    default: break;
    }
    return EDS_ERR_OK;
}

} // namespace hdr
