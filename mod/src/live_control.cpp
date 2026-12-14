#include "live_control.hpp"

#include <Geode/loader/Mod.hpp>
#include <Geode/loader/SettingV3.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/binding/FMODAudioEngine.hpp>
#include <Geode/binding/GameLevelManager.hpp>
#include <Geode/binding/GameManager.hpp>
#include <Geode/binding/MusicDownloadManager.hpp>
#include <Geode/binding/PlayLayer.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <sstream>

using namespace geode::prelude;

namespace {

std::string trim(std::string s) {
    auto isSpace = [](unsigned char c) { return std::isspace(c) != 0; };
    while (!s.empty() && isSpace(static_cast<unsigned char>(s.front()))) {
        s.erase(s.begin());
    }
    while (!s.empty() && isSpace(static_cast<unsigned char>(s.back()))) {
        s.pop_back();
    }
    return s;
}

std::string toLower(std::string s) {
    for (auto& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string jsonString(matjson::Value const& object, std::string const& key) {
    auto found = object.get(key);
    if (!found) return {};
    auto value = std::move(found).unwrap();
    auto text = value.asString();
    if (!text) return {};
    return std::move(text).unwrap();
}

double jsonNumber(matjson::Value const& object, std::string const& key, double fallback) {
    auto found = object.get(key);
    if (!found) return fallback;
    auto value = std::move(found).unwrap();
    auto number = value.asDouble();
    if (!number) return fallback;
    return std::move(number).unwrap();
}

int jsonInt(matjson::Value const& object, std::string const& key, int fallback) {
    return static_cast<int>(jsonNumber(object, key, static_cast<double>(fallback)));
}

long long nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

} // namespace

LiveControl* LiveControl::get() {
    static LiveControl instance;
    return &instance;
}

void LiveControl::notify(std::string const& text, geode::NotificationIcon icon) const {
    Notification::create(text, icon)->show();
}

void LiveControl::init() {
    if (m_started) return;
    m_started = true;

    loadLevels();

    listenForSettingChanges<bool>("enabled", [](bool enabled) {
        if (enabled) {
            LiveControl::get()->poll();
        }
    });

    if (Mod::get()->getSettingValue<bool>("enabled")) {
        poll();
    }
}

void LiveControl::loadLevels() {
    if (m_levelsLoaded) return;
    m_levelsLoaded = true;

    auto path = Mod::get()->getResourcesDir() / "levels.json";
    std::ifstream file(path.string(), std::ios::binary);
    if (!file) {
        log::warn("Could not open level list at {}", path.string());
        return;
    }

    std::stringstream buffer;
    buffer << file.rdbuf();

    auto parsed = matjson::parse(buffer.str());
    if (!parsed) {
        log::warn("levels.json is not valid JSON");
        return;
    }

    auto root = std::move(parsed).unwrap();
    auto levelsField = root.get("levels");
    if (!levelsField) return;

    auto levelsResult = std::move(levelsField).unwrap().asArray();
    if (!levelsResult) return;
    auto levels = std::move(levelsResult).unwrap();

    for (auto const& item : levels) {
        auto name = jsonString(item, "name");
        int id = jsonInt(item, "id", 0);
        if (!name.empty() && id > 0) {
            m_levels[toLower(trim(name))] = id;
        }
    }

    log::info("Loaded {} levels for chat requests", m_levels.size());
}

void LiveControl::poll() {
    if (!m_started) return;
    if (!Mod::get()->getSettingValue<bool>("enabled")) return;
    if (m_pollInFlight) return;

    auto base = trim(Mod::get()->getSettingValue<std::string>("bridge-url"));
    while (!base.empty() && base.back() == '/') {
        base.pop_back();
    }
    if (base.empty()) return;

    std::string url = base + "/events";
    if (m_synced) {
        url += fmt::format("?since={}", m_lastEventId);
    }

    m_pollInFlight = true;
    web::WebRequest request;
    geode::async::spawn(request.get(url), [this](web::WebResponse response) {
        m_pollInFlight = false;

        if (response.code() == 200) {
            auto body = response.string();
            if (body) {
                onEventsJson(std::move(body).unwrap());
            }
        }

        schedulePoll();
    });
}

void LiveControl::schedulePoll() {
    geode::async::spawn(arc::sleep(asp::Duration::fromMillis(500)), [this] {
        poll();
    });
}

void LiveControl::onEventsJson(std::string const& body) {
    auto parsed = matjson::parse(body);
    if (!parsed) return;

    auto root = std::move(parsed).unwrap();
    int latest = jsonInt(root, "latest", m_lastEventId);

    if (!m_synced) {
        // First reply only gives the current cursor. Ignore old events.
        m_synced = true;
        m_lastEventId = latest;
        return;
    }

    auto eventsField = root.get("events");
    if (eventsField) {
        auto eventsResult = std::move(eventsField).unwrap().asArray();
        if (eventsResult) {
            auto events = std::move(eventsResult).unwrap();
            for (auto const& event : events) {
                handleEvent(event);
            }
        }
    }

    if (latest > m_lastEventId) {
        m_lastEventId = latest;
    }
}

void LiveControl::handleEvent(matjson::Value const& event) {
    int id = jsonInt(event, "id", 0);
    if (id > m_lastEventId) {
        m_lastEventId = id;
    }

    auto type = jsonString(event, "type");
    auto user = jsonString(event, "user");
    auto action = jsonString(event, "action");
    double seconds = jsonNumber(event, "seconds", 0);

    if (type == "level_request") {
        if (Mod::get()->getSettingValue<bool>("level-requests")) {
            openLevelRequest(jsonString(event, "name"));
        }
        return;
    }

    if (type == "notice") {
        auto message = jsonString(event, "message");
        if (!message.empty()) {
            notify(message, NotificationIcon::Info);
        }
        return;
    }

    if (type == "gift") {
        auto gift = jsonString(event, "gift");
        auto who = user.empty() ? std::string("Viewer") : user;

        if (action.empty() || action == "none") {
            notify(fmt::format("{} sent {}", who, gift.empty() ? "a gift" : gift), NotificationIcon::Info);
            return;
        }

        applyAction(action, seconds, fmt::format("{} ({})", who, gift.empty() ? "gift" : gift));
        return;
    }

    if (type == "follow") {
        auto who = user.empty() ? std::string("Viewer") : user;

        if (action.empty() || action == "none") {
            notify(fmt::format("{} followed!", who), NotificationIcon::Success);
            return;
        }

        applyAction(action, seconds, fmt::format("{} (follow)", who));
    }
}

void LiveControl::applyAction(std::string const& action, double seconds, std::string const& source) {
    if (action == "reset") {
        auto playLayer = PlayLayer::get();
        if (!playLayer) return;

        resetTimeScale();
        playLayer->resetLevelFromStart();
        notify(fmt::format("Reset by {}", source), NotificationIcon::Warning);
        return;
    }

    float multiplier = 1.f;
    if (action == "slow") {
        multiplier = static_cast<float>(Mod::get()->getSettingValue<double>("slow-speed"));
    } else if (action == "speed") {
        multiplier = static_cast<float>(Mod::get()->getSettingValue<double>("fast-speed"));
    } else {
        return;
    }

    if (!PlayLayer::get()) {
        log::debug("Ignoring {}: no active level", action);
        return;
    }

    multiplier = std::clamp(multiplier, 0.25f, 2.0f);

    if (seconds <= 0) {
        seconds = Mod::get()->getSettingValue<double>("effect-seconds");
    }
    seconds = std::clamp(seconds, 0.5, 60.0);

    m_effectGeneration++;
    auto generation = m_effectGeneration;

    if (auto scheduler = CCScheduler::get()) {
        scheduler->setTimeScale(multiplier);
    }

    auto text = action == "slow"
        ? fmt::format("Slow x{} for {}s by {}", multiplier, static_cast<int>(seconds), source)
        : fmt::format("Fast x{} for {}s by {}", multiplier, static_cast<int>(seconds), source);
    notify(text, NotificationIcon::Info);

    geode::async::spawn(
        arc::sleep(asp::Duration::fromMillis(static_cast<unsigned long long>(seconds * 1000.0))),
        [this, generation] {
            if (generation == m_effectGeneration) {
                resetTimeScale();
            }
        }
    );
}

void LiveControl::resetTimeScale() {
    if (auto scheduler = CCScheduler::get()) {
        scheduler->setTimeScale(1.f);
    }
}

void LiveControl::onLevelExit() {
    m_effectGeneration++;
    resetTimeScale();
}

void LiveControl::openLevelRequest(std::string const& rawName) {
    loadLevels();

    auto name = trim(rawName);
    if (name.empty()) return;

    if (m_busy) {
        notify("A level is already opening...", NotificationIcon::Warning);
        return;
    }

    auto found = m_levels.find(toLower(name));
    if (found == m_levels.end()) {
        notify(fmt::format("Level not found: {}", name), NotificationIcon::Error);
        return;
    }

    auto cooldownMs = static_cast<long long>(
        Mod::get()->getSettingValue<double>("level-cooldown") * 1000.0
    );
    auto now = nowMs();
    if (cooldownMs > 0 && m_lastRequestMs != 0 && now - m_lastRequestMs < cooldownMs) {
        notify("Level requests are on cooldown", NotificationIcon::Warning);
        return;
    }
    m_lastRequestMs = now;

    openLevelById(found->second, name);
}

void LiveControl::openLevelById(int id, std::string const& name) {
    auto glm = GameLevelManager::sharedState();
    if (!glm) return;

    // Official main levels are built into the game.
    if (id >= 1 && id <= 22) {
        auto level = glm->getMainLevel(id, false);
        if (level) {
            openLevel(level);
        } else {
            notify(fmt::format("Could not load {}", name), NotificationIcon::Error);
        }
        return;
    }

    if (auto saved = glm->getSavedLevel(id)) {
        openLevel(saved);
        return;
    }

    m_busy = true;
    m_pendingId = id;
    m_pendingName = name;
    glm->m_levelDownloadDelegate = this;
    glm->downloadLevel(id, false, 0);
    notify(fmt::format("Downloading {}...", name), NotificationIcon::Loading);
}

void LiveControl::levelDownloadFinished(GJGameLevel* level) {
    auto glm = GameLevelManager::sharedState();
    if (glm && glm->m_levelDownloadDelegate == this) {
        glm->m_levelDownloadDelegate = nullptr;
    }
    m_busy = false;

    if (!level) {
        notify(fmt::format("Download failed: {}", m_pendingName), NotificationIcon::Error);
        return;
    }

    if (glm) {
        glm->saveLevel(level);
    }
    openLevel(level);
}

void LiveControl::levelDownloadFailed(int response) {
    auto glm = GameLevelManager::sharedState();
    if (glm && glm->m_levelDownloadDelegate == this) {
        glm->m_levelDownloadDelegate = nullptr;
    }
    m_busy = false;

    log::warn("Level download failed: {}", response);
    notify(
        fmt::format("Download failed: {}", m_pendingName.empty() ? "level" : m_pendingName),
        NotificationIcon::Error
    );
}

void LiveControl::openLevel(GJGameLevel* level) {
    if (!level) return;

    resetTimeScale();

    // Geometry Dash downloads Newgrounds songs by itself when a level starts.
    // Preload the custom song here so it is more likely ready on time.
    // NONG songs cannot be downloaded from the game servers.
    int songId = level->m_songID;
    if (songId > 0) {
        auto music = MusicDownloadManager::sharedState();
        if (music && !music->isSongDownloaded(songId)) {
            music->downloadCustomSong(songId);
            log::info("Preloading song {}", songId);
        }
    }

    auto name = std::string(level->m_levelName);

    if (auto audio = FMODAudioEngine::sharedEngine()) {
        audio->stopAllMusic(true);
        audio->playEffect("playSound_01.ogg", 1.f, 0.f, .3f);
    }

    if (auto gameManager = GameManager::sharedState()) {
        gameManager->m_sceneEnum = 3;
    }

    auto scene = PlayLayer::scene(level, false, false);
    if (!scene) {
        notify("Could not open level", NotificationIcon::Error);
        return;
    }

    CCDirector::sharedDirector()->replaceScene(CCTransitionFade::create(0.5f, scene));
    notify(fmt::format("Opening {}", name.empty() ? "level" : name), NotificationIcon::Success);
}
