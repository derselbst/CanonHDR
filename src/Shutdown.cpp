#include "Shutdown.h"

#include <atomic>
#include <csignal>

#ifdef _WIN32
#include <windows.h>
#else
#include <signal.h>
#endif

namespace hdr::shutdown {
namespace {

std::atomic<int> g_count{0};
std::atomic<bool> g_urgent{false};
std::atomic<const char*> g_reason{""};

void record(const char* why) {
    g_reason.store(why);
    g_count.fetch_add(1);
}

#ifdef _WIN32
HANDLE g_cleanupDone = nullptr;

void onSignal(int sig) {
    std::signal(sig, onSignal); // the CRT resets the handler to SIG_DFL before calling it
    record(sig == SIGTERM ? "SIGTERM" : "SIGINT");
}

BOOL WINAPI onConsoleCtrl(DWORD type) {
    switch (type) {
    case CTRL_C_EVENT:
        record("Ctrl+C");
        return TRUE;
    case CTRL_BREAK_EVENT:
        record("Ctrl+Break");
        return TRUE;
    case CTRL_CLOSE_EVENT:
    case CTRL_LOGOFF_EVENT:
    case CTRL_SHUTDOWN_EVENT:
        g_urgent.store(true);
        record(type == CTRL_CLOSE_EVENT ? "console closed" : (type == CTRL_LOGOFF_EVENT ? "logoff" : "system shutdown"));
        // Windows kills the process as soon as this returns (hard limit ~5 s).
        if (g_cleanupDone) WaitForSingleObject(g_cleanupDone, 4500);
        return TRUE;
    default:
        return FALSE;
    }
}
#else
void onSignal(int sig) {
    record(sig == SIGTERM ? "SIGTERM" : (sig == SIGHUP ? "SIGHUP" : "SIGINT"));
}
#endif

} // namespace

void install() {
#ifdef _WIN32
    g_cleanupDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    SetConsoleCtrlHandler(onConsoleCtrl, TRUE);
    std::signal(SIGTERM, onSignal);
#else
    struct sigaction sa {};
    sa.sa_handler = onSignal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0; // no SA_RESTART: blocking reads return EINTR so prompts can abort
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGHUP, &sa, nullptr);
#endif
}

bool requested() { return g_count.load() > 0; }

bool forced() { return g_count.load() > 1; }

bool urgent() { return g_urgent.load(); }

const char* reason() { return g_reason.load(); }

void notifyCleanupDone() {
#ifdef _WIN32
    if (g_cleanupDone) SetEvent(g_cleanupDone);
#endif
}

} // namespace hdr::shutdown
