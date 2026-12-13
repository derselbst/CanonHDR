#pragma once

#include "Camera.h"
#include "Config.h"
#include "Scheduler.h"

#include <string>
#include <vector>

// Interactive prompts. All input functions throw shutdown::AbortRequested on EOF or stop request.
namespace hdr::console {

std::string readLine(const std::string& prompt);
bool askYesNo(const std::string& prompt, bool def);
int askInt(const std::string& prompt, int def, int min, int max);
double askDouble(const std::string& prompt, double def, double min, double max);
// allowZero: "0" means unset/none.
double askDuration(const std::string& prompt, double def, bool allowZero);
// Returns the 0-based index of the chosen option.
int askChoice(const std::string& prompt, const std::vector<std::string>& options, int def);

// Interactive configuration of one camera. Returns false if the user excluded the camera.
// cfg holds defaults (e.g. from the INI file) and receives the final settings.
bool configureCamera(Camera& cam, CameraConfig& cfg, bool haveSavedConfig, CameraJob& job);
void configureGlobal(GlobalConfig& global, std::size_t cameraCount);

} // namespace hdr::console
