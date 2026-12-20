#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GameManager.hpp>
#include <Geode/modify/CCDisplayLinkDirector.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>

using namespace geode::prelude;

// ---------------------------------------------------------------------------
// Settings, cached so the per-frame hooks never look them up.
// ---------------------------------------------------------------------------
namespace {
    bool g_fpsOn = true;
    int g_fps = 240;
    bool g_tpsOn = true;
    int g_tps = 480;

    // TPS bypass state.
    bool g_inStep = false;         // true while we run one of our own physics ticks
    bool g_lastStep = true;        // true on the last tick of the current frame
    bool g_hookChecked = false;    // have we confirmed getModifiedDelta is reachable?
    bool g_hookSeen = false;
    bool g_tpsUnsupported = false; // set if the game build inlines getModifiedDelta
    float g_skippedVisibilityDt = 0.f;

    // Never simulate more than this much real time in one frame. After a big
    // lag spike the game slows down for a moment instead of freezing while it
    // tries to catch up thousands of ticks.
    constexpr double MAX_CATCH_UP_SECONDS = 1.0 / 20.0;

    // Frame pacing. The game's own frame timer on macOS is uneven (a 750 FPS
    // target gave 700-1000+) and tops out near 1000 ticks a second, so we ask
    // it to tick as fast as it can and let our own clock decide when frames
    // are drawn.
    using Clock = std::chrono::steady_clock;
    bool g_pacing = false;
    Clock::time_point g_nextFrame{};

    void applyFPS() {
        auto gm = GameManager::get();
        if (!gm) return;

        if (g_fpsOn) {
#ifdef GEODE_IS_MACOS
            // macOS paces frames to the display (60Hz here) unless V-Sync is off
            // and the game uses its timer-based loop.
            PlatformToolbox::toggleVerticalSync(false);
            PlatformToolbox::toggleForceTimer(true);
#endif
            int fps = g_fps;
#ifdef GEODE_IS_IOS
            // iOS draws through the screen's display link, which can't go past
            // the screen's refresh rate (60Hz, or 120Hz on ProMotion screens).
            fps = std::min(fps, 120);
#endif
#ifdef GEODE_IS_IOS
            g_pacing = false;
            CCDirector::get()->setAnimationInterval(1.0 / static_cast<double>(fps));
#else
            g_pacing = true;
            g_nextFrame = Clock::now();
            // Ask for the fastest tick the timer can give (about 1 ms in practice).
            double const tickRate = std::max(2.0 * fps, 2000.0);
            CCDirector::get()->setAnimationInterval(1.0 / tickRate);
#endif
        }
        else {
            g_pacing = false;
#ifdef GEODE_IS_MACOS
            PlatformToolbox::toggleVerticalSync(gm->m_vsyncEnabled);
#endif
            // Let the game put back its own frame rate setting.
            gm->updateCustomFPS();
        }
    }

    template <class T>
    void bindSetting(char const* key, T& target, void (*onChange)() = nullptr) {
        using Stored = std::conditional_t<std::is_same_v<T, bool>, bool, int64_t>;
        target = static_cast<T>(Mod::get()->getSettingValue<Stored>(key));
        listenForSettingChanges<Stored>(key, [&target, onChange](Stored value) {
            target = static_cast<T>(value);
            if (onChange) onChange();
        });
    }
}

$on_mod(Loaded) {
    bindSetting("fps-enabled", g_fpsOn, applyFPS);
    bindSetting("fps", g_fps, applyFPS);
    bindSetting("tps-enabled", g_tpsOn);
    bindSetting("tps", g_tps);
}

// Apply the frame rate once the game is fully up.
$on_game(Loaded) {
    applyFPS();
}

// ---------------------------------------------------------------------------
// FPS bypass: the game resets the frame rate from its own settings in
// updateCustomFPS (startup, graphics options). Put ours back right after.
// ---------------------------------------------------------------------------
class $modify(FTBGameManager, GameManager) {
    void updateCustomFPS() {
        GameManager::updateCustomFPS();
        if (g_fpsOn) applyFPS();
    }
};

// The game's timer on macOS can't tick faster than about 1000 times a second.
// So on each tick we draw every frame that falls due before the next tick
// (about 1 ms away), waiting precisely for each one. Below 1000 FPS that's
// zero or one frame per tick; above it, several frames per tick.
class $modify(FTBDirector, CCDisplayLinkDirector) {
    void mainLoop() {
        if (!g_pacing) {
            CCDisplayLinkDirector::mainLoop();
            return;
        }

        auto const frame = std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double>(1.0 / static_cast<double>(std::max(g_fps, 1)))
        );
        // Stop before the next timer tick, so the game still handles input
        // and other events between ticks.
        auto const windowEnd = Clock::now() + std::chrono::microseconds(900);

        while (true) {
            auto now = Clock::now();
            if (now < g_nextFrame) {
                // Not due before the next tick: let that tick draw it.
                if (g_nextFrame > windowEnd) return;
                while (Clock::now() < g_nextFrame) std::this_thread::yield();
                now = Clock::now();
            }

            g_nextFrame += frame;
            // If we've fallen more than a frame behind (the Mac can't keep up
            // with the target), start counting from now instead of rushing.
            if (now - g_nextFrame > frame) g_nextFrame = now;

            CCDisplayLinkDirector::mainLoop();

            if (Clock::now() >= windowEnd) return;
        }
    }
};

// ---------------------------------------------------------------------------
// TPS bypass
//
// Normally GJBaseGameLayer::update takes the frame time, rounds it to whole
// 1/240 s ticks in getModifiedDelta, and runs that many ticks.
//
// Instead we keep our own clock, work out how many 1/TPS ticks fit into the
// time that has passed, and call the game's update once per tick with exactly
// 1/TPS. getModifiedDelta is told to pass that value through untouched. With a
// delta below 1/120 s the game runs exactly one physics step, so each call is
// one tick at our rate.
// ---------------------------------------------------------------------------
class $modify(FTBGameLayer, GJBaseGameLayer) {
    struct Fields {
        double m_clock = 0.0;
    };

    double getModifiedDelta(float dt) {
        if (g_inStep) {
            g_hookSeen = true;
            return static_cast<double>(dt);
        }
        return GJBaseGameLayer::getModifiedDelta(dt);
    }

    void update(float dt) {
        auto fields = m_fields.self();

        // Fall back to the normal game when off, unsupported, or while the
        // game is holding still after unpausing.
        if (!g_tpsOn || g_tpsUnsupported || m_resumeTimer > 0) {
            fields->m_clock = 0.0;
            GJBaseGameLayer::update(dt);
            return;
        }

        double const tickTime = 1.0 / static_cast<double>(std::max(g_tps, 1));

        fields->m_clock = std::min(fields->m_clock + dt, MAX_CATCH_UP_SECONDS);
        int const ticks = static_cast<int>(std::floor(fields->m_clock / tickTime));
        if (ticks <= 0) {
            // Frame rate is higher than the tick rate: nothing to simulate yet.
            return;
        }
        fields->m_clock -= ticks * tickTime;

        // Time warp slows physics by shrinking each tick, like the game does.
        float const tickDt =
            static_cast<float>(tickTime) * std::min(m_gameState.m_timeWarp, 1.f);

        // Start each frame with no leftover from the game's own rounding.
        m_extraDelta = 0.0;

        for (int i = 0; i < ticks; ++i) {
            g_lastStep = (i == ticks - 1);
            g_inStep = true;
            g_hookSeen = false;
            GJBaseGameLayer::update(tickDt);
            g_inStep = false;

            if (!g_hookChecked) {
                g_hookChecked = true;
                if (!g_hookSeen) {
                    // This game build doesn't call getModifiedDelta from update,
                    // so the bypass can't work. Go back to the normal game.
                    g_tpsUnsupported = true;
                    log::warn("getModifiedDelta was not called from update; TPS bypass disabled");
                    Loader::get()->queueInMainThread([] {
                        Notification::create(
                            "TPS Bypass doesn't work on this game version. Using normal 240 TPS.",
                            NotificationIcon::Warning
                        )->show();
                    });
                    break;
                }
            }
        }

        g_lastStep = true;
        m_extraDelta = 0.0;
    }
};

// ---------------------------------------------------------------------------
// Object visibility is the most expensive part of an update and only matters
// for the frame that gets drawn, so only run it on the last tick of a frame.
// The skipped time is added on, so anything timed by it stays in step.
// ---------------------------------------------------------------------------
class $modify(FTBPlayLayer, PlayLayer) {
    void updateVisibility(float dt) {
        if (g_inStep && !g_lastStep) {
            g_skippedVisibilityDt += dt;
            return;
        }
        float const total = dt + g_skippedVisibilityDt;
        g_skippedVisibilityDt = 0.f;
        PlayLayer::updateVisibility(total);
    }
};
