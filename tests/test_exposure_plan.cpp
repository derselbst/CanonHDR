#include "Config.h"
#include "ExposurePlan.h"
#include "PropertyTables.h"

#include <cmath>
#include <cstdio>
#include <string>

using namespace hdr;

static int g_failures = 0;

#define CHECK(cond)                                                                 \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);    \
            ++g_failures;                                                           \
        }                                                                           \
    } while (0)

static bool near(double a, double b, double relTol = 0.03) {
    return std::fabs(a - b) <= relTol * std::fabs(b);
}

static void testPropertyTables() {
    CHECK(near(*tvSeconds(0x38), 1.0, 1e-9));
    CHECK(near(*tvSeconds(0x70), 1.0 / 125, 0.03));
    CHECK(!tvSeconds(kTvBulb));
    CHECK(near(*isoValue(0x48), 100, 1e-9));
    CHECK(near(*isoValue(0x60), 800, 1e-9));
    CHECK(isoLabel(0x4B) == "125");
    CHECK(*nearestIsoCode(130, allIsoCodes()) == 0x4B);
    CHECK(*nearestTvCode(1.0 / 125, allTvCodes()) == 0x70);

    CHECK(near(*parseDuration("1/125"), 0.008, 1e-9));
    CHECK(near(*parseDuration("2m"), 120, 1e-9));
    CHECK(near(*parseDuration("1m30s"), 90, 1e-9));
    CHECK(near(*parseDuration("1h"), 3600, 1e-9));
    CHECK(near(*parseDuration("0.5"), 0.5, 1e-9));
    CHECK(!parseDuration("abc"));
    CHECK(!parseDuration("1m30"));
    CHECK(!parseDuration("-3"));

    auto raw = decodeImageQuality(0x0064FF0F); // RAW (CR2) only
    CHECK(raw.known && raw.rawOnly && raw.filesPerShot == 1);
    auto rawJpeg = decodeImageQuality(0x00640013); // RAW + JPEG L fine
    CHECK(rawJpeg.known && !rawJpeg.rawOnly && rawJpeg.filesPerShot == 2 && rawJpeg.hasJpegOrHeif);
    auto jpeg = decodeImageQuality(0x0013FF0F); // JPEG L fine
    CHECK(jpeg.known && !jpeg.rawOnly && jpeg.filesPerShot == 1 && jpeg.hasJpegOrHeif);
    CHECK(!decodeImageQuality(0xFFFFFFFF).known);

    CHECK(tempStatusLabel(0x00000000) == "Normal");
    CHECK(tempStatusLabel(0x00000004) == "Shooting prohibited");
    CHECK(tempStatusLabel(0x00020001).find("movie recording restricted") != std::string::npos);
    CHECK(batteryLabel(42) == "42 %");
    CHECK(batteryLabel(0xFFFFFFFF) == "AC / n/a");
}

static void testRoles() {
    PlanInput in;
    in.strategy = Strategy::BulbOnly;
    in.isoPolicy = IsoPolicy::Fixed;
    in.refSeconds = 60;
    in.refIso = 100;
    in.shots = 3;
    in.evStep = 2;
    in.minBulbSeconds = 1;

    in.role = RefRole::Brightest;
    auto p = buildPlan(in);
    CHECK(p.ok() && p.shots.size() == 3);
    if (p.ok()) {
        CHECK(near(p.shots[0].seconds, 3.75) && near(p.shots[1].seconds, 15) && near(p.shots[2].seconds, 60));
    }

    in.role = RefRole::Darkest;
    p = buildPlan(in);
    CHECK(p.ok() && near(p.shots[2].seconds, 960));

    in.role = RefRole::Average;
    in.order = ShotOrder::BrightToDark;
    p = buildPlan(in);
    CHECK(p.ok() && near(p.shots[0].seconds, 240) && near(p.shots[1].seconds, 60) && near(p.shots[2].seconds, 15));

    in.shots = 2; // even: reference between the two shots
    in.order = ShotOrder::DarkToBright;
    p = buildPlan(in);
    CHECK(p.ok() && near(p.shots[0].seconds, 30) && near(p.shots[1].seconds, 120));
}

static void testFixedOutOfRange() {
    PlanInput in;
    in.strategy = Strategy::ManualTv;
    in.isoPolicy = IsoPolicy::Fixed;
    in.role = RefRole::Darkest;
    in.refSeconds = 8;
    in.refIso = 100;
    in.shots = 3;
    in.evStep = 2; // 8, 32, 128 s -> 128 s impossible in M
    auto p = buildPlan(in);
    CHECK(!p.ok());
    CHECK(p.error.find("Bulb") != std::string::npos);

    in.refSeconds = 1.0 / 60;
    in.role = RefRole::Darkest;
    p = buildPlan(in); // 1/60, 1/15, 1/4
    CHECK(p.ok());
    if (p.ok()) {
        CHECK(p.shots[0].tvCode == 0x68);
        CHECK(p.shots[1].tvCode == 0x58);
        CHECK(p.shots[2].tvCode == 0x48);
    }
}

static void testCompensate() {
    // Darkest target 1/8 s @ ISO 800 with 1 s min bulb -> 1 s @ ISO 100.
    PlanInput in;
    in.strategy = Strategy::BulbOnly;
    in.isoPolicy = IsoPolicy::Compensate;
    in.role = RefRole::Darkest;
    in.refSeconds = 1.0 / 8;
    in.refIso = 800;
    in.shots = 4;
    in.evStep = 2;
    in.minBulbSeconds = 1;
    auto p = buildPlan(in);
    CHECK(p.ok());
    if (p.ok()) {
        CHECK(near(p.shots[0].seconds, 1) && near(p.shots[0].iso, 100));
        CHECK(near(p.shots[1].seconds, 1) && near(p.shots[1].iso, 400));
        CHECK(near(p.shots[2].seconds, 2) && near(p.shots[2].iso, 800));
        for (const auto& s : p.shots) CHECK(std::fabs(s.evError) < 0.05);
    }

    // Lowest ISO already reached -> error with hint.
    in.refIso = 100;
    in.settableIso = {0x48, 0x50, 0x58, 0x60};
    p = buildPlan(in);
    CHECK(!p.ok());
    CHECK(p.error.find("headroom") != std::string::npos);
}

static void testPreferLowIso() {
    // Brightest target 480 s @ ISO 100 with t_max = 120 s -> 120 s @ ISO 400.
    PlanInput in;
    in.strategy = Strategy::BulbOnly;
    in.isoPolicy = IsoPolicy::PreferLowIso;
    in.role = RefRole::Brightest;
    in.refSeconds = 480;
    in.refIso = 100;
    in.isoMin = 100;
    in.tMax = 120;
    in.shots = 3;
    in.evStep = 2;
    auto p = buildPlan(in);
    CHECK(p.ok());
    if (p.ok()) {
        const auto& b = p.shots.back();
        CHECK(near(b.seconds, 120) && near(b.iso, 400));
        CHECK(near(p.shots[1].seconds, 120) && near(p.shots[1].iso, 100));
        CHECK(near(p.shots[0].seconds, 30) && near(p.shots[0].iso, 100));
    }

    in.isoMax = 200; // cannot reach 480 s-equivalent within 120 s
    p = buildPlan(in);
    CHECK(!p.ok());
}

static void testExplicit() {
    PlanInput in;
    in.strategy = Strategy::BulbOnly;
    in.isoPolicy = IsoPolicy::Explicit;
    in.refSeconds = 30;
    in.refIso = 100;
    in.explicitShots = {{30, 100}, {120, 100}, {240, 400}};
    auto p = buildPlan(in);
    CHECK(p.ok() && p.shots.size() == 3);
    if (p.ok()) {
        CHECK(near(p.shots[2].targetEv, 5, 1e-6));
        CHECK(near(p.shots[2].iso, 400));
    }
}

static void testConfigRoundTrip() {
    AppConfig cfg;
    cfg.global.sync = SyncMode::Synchronized;
    cfg.global.sets = 3;
    cfg.global.setDelaySeconds = 10;
    cfg.global.batteryWarnPercent = 30;
    cfg.global.batteryStopPercent = 10;
    cfg.global.cardWarnSets = 4;
    cfg.global.tempPause = false;
    CameraConfig c;
    c.bodyId = "123456";
    c.name = "EOS 5D Mark IV";
    c.role = RefRole::Brightest;
    c.refSeconds = 240;
    c.isoPolicy = IsoPolicy::PreferLowIso;
    c.explicitShots = {{1.0 / 8, 100}, {60, 800}};
    c.darkFrame = true;
    c.bulbMethod = BulbMethod::BulbCmd;
    c.mlu = MluMode::Sdk;
    cfg.cameras[c.bodyId] = c;

    const std::string path = "test_config_roundtrip.ini";
    std::string err;
    CHECK(saveConfig(path, cfg, err));
    AppConfig loaded;
    CHECK(loadConfig(path, loaded, err));
    CHECK(loaded.global.sync == SyncMode::Synchronized && loaded.global.sets == 3);
    CHECK(loaded.global.batteryWarnPercent == 30 && loaded.global.batteryStopPercent == 10);
    CHECK(loaded.global.cardWarnSets == 4 && !loaded.global.tempPause);
    CHECK(loaded.cameras.count("123456") == 1);
    if (loaded.cameras.count("123456")) {
        const auto& l = loaded.cameras["123456"];
        CHECK(l.name == "EOS 5D Mark IV" && l.role == RefRole::Brightest && near(l.refSeconds, 240));
        CHECK(l.isoPolicy == IsoPolicy::PreferLowIso && l.darkFrame && l.bulbMethod == BulbMethod::BulbCmd);
        CHECK(l.mlu == MluMode::Sdk && l.explicitShots.size() == 2);
    }
    std::remove(path.c_str());
}

int main() {
    testPropertyTables();
    testRoles();
    testFixedOutOfRange();
    testCompensate();
    testPreferLowIso();
    testExplicit();
    testConfigRoundTrip();
    if (g_failures == 0) std::printf("All tests passed.\n");
    return g_failures == 0 ? 0 : 1;
}
