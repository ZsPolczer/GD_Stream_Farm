#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include "live_control.hpp"

using namespace geode::prelude;

$on_mod(Loaded) {
    LiveControl::get()->init();
}

class $modify(LiveControlPlayLayer, PlayLayer) {
    void onQuit() {
        LiveControl::get()->onLevelExit();
        PlayLayer::onQuit();
    }

    void onExit() {
        LiveControl::get()->onLevelExit();
        PlayLayer::onExit();
    }
};
