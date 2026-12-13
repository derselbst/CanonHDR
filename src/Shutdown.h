#pragma once

// Process-wide stop requests from SIGINT/SIGTERM/SIGHUP and Windows console control events.
namespace hdr::shutdown {

void install();
bool requested();
// A second signal: skip best-effort restores, only end exposures and exit.
bool forced();
// Console closed / logoff / system shutdown: only a few seconds remain before the process is killed.
bool urgent();
const char* reason();
// Unblocks the Windows close/logoff/shutdown handler, which must not return before cleanup ends.
void notifyCleanupDone();

struct AbortRequested {};

} // namespace hdr::shutdown
