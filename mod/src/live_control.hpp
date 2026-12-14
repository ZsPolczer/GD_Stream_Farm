#pragma once

#include <Geode/Geode.hpp>
#include <Geode/binding/GJGameLevel.hpp>
#include <Geode/binding/LevelDownloadDelegate.hpp>
#include <Geode/ui/Notification.hpp>
#include <matjson.hpp>

#include <string>
#include <unordered_map>

class LiveControl : public LevelDownloadDelegate {
public:
    static LiveControl* get();

    void init();
    void onLevelExit();

    void levelDownloadFinished(GJGameLevel* level) override;
    void levelDownloadFailed(int response) override;

private:
    LiveControl() = default;

    void loadLevels();
    void poll();
    void schedulePoll();
    void onEventsJson(std::string const& body);
    void handleEvent(matjson::Value const& event);
    void applyAction(std::string const& action, double seconds, std::string const& source);
    void resetTimeScale();
    void openLevelRequest(std::string const& rawName);
    void openLevelById(int id, std::string const& name);
    void openLevel(GJGameLevel* level);
    void notify(std::string const& text, geode::NotificationIcon icon) const;

    bool m_started = false;
    bool m_synced = false;
    bool m_pollInFlight = false;
    bool m_busy = false;
    bool m_levelsLoaded = false;

    int m_lastEventId = 0;
    int m_pendingId = 0;
    unsigned long long m_effectGeneration = 0;
    long long m_lastRequestMs = 0;

    std::string m_pendingName;
    std::unordered_map<std::string, int> m_levels;
};
