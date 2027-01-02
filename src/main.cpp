#include <Geode/Geode.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/ui/ScrollLayer.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/general.hpp>
#include <Geode/utils/file.hpp>
#include <Geode/modify/FLAlertLayer.hpp>
#include <Geode/modify/CCLayer.hpp>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <functional>
#include <cstdint>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace geode::prelude;

namespace emi {
    struct IndexSource {
        std::string name;
        std::string apiURL;
        bool pinned = false;
        int unpinnedPosition = -1;
        std::string targetGeodeVersion;
    };

    struct HealthReport {
        std::string state;
        int httpCode = 0;
        long long durationMs = 0;
        std::string detail;
    };

    static std::unordered_map<std::string, HealthReport> healthReports;

    static std::vector<IndexSource> sources;
    static int selected = 0;
    static std::string indexSearchText;
    static std::unordered_set<int> activeIndexTags;
    static int indexSortMode = 0; // 0 default, 1 A-Z, 2 recently listed, 3 Z-A
    static std::unordered_set<std::string> healthChecksInFlight;
    static bool enabled = false;
    static bool unverified = false;
    static std::string latestVersion = "xd";
    static constexpr size_t MAX_SOURCES = 32;


    static std::string trim(std::string value) {
        auto first = value.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return {};
        auto last = value.find_last_not_of(" \t\r\n");
        return value.substr(first, last - first + 1);
    }

    static std::string normalizeAPIBaseURL(std::string url);

    static std::string targetGeodeVersion() {
        if (!Mod::get()->getSettingValue<bool>("override-index-target-versions")) {
            auto installed = Loader::get()->getVersion().toNonVString();
            auto first = installed.find('.');
            if (first != std::string::npos && installed.substr(0, first) == "6") return installed;
            return "6.2.0";
        }
        auto target = trim(Mod::get()->getSettingValue<std::string>("target-geode-version"));
        if (!target.empty() && target.front() == 'v') target.erase(target.begin());
        auto validSixVersion = [](std::string const& value) {
            auto firstDot = value.find('.');
            auto secondDot = firstDot == std::string::npos ? std::string::npos : value.find('.', firstDot + 1);
            if (firstDot == std::string::npos || secondDot == std::string::npos ||
                value.find('.', secondDot + 1) != std::string::npos || value.substr(0, firstDot) != "6") return false;
            for (size_t i = 0; i < value.size(); ++i) {
                if (i == firstDot || i == secondDot) continue;
                if (!std::isdigit(static_cast<unsigned char>(value[i]))) return false;
            }
            return firstDot > 0 && secondDot > firstDot + 1 && secondDot + 1 < value.size();
        };
        if (validSixVersion(target)) return target;
        auto installed = Loader::get()->getVersion().toNonVString();
        if (validSixVersion(installed)) return installed;
        return "6.2.0";
    }

    static void save() {
        std::ostringstream out;
        for (auto const& source : sources) {
            auto name = source.name;
            auto apiURL = source.apiURL;
            std::replace(name.begin(), name.end(), '\t', ' ');
            std::replace(name.begin(), name.end(), '\n', ' ');
            std::replace(apiURL.begin(), apiURL.end(), '\t', ' ');
            std::replace(apiURL.begin(), apiURL.end(), '\n', ' ');
            auto targetVersion = source.targetGeodeVersion;
            std::replace(targetVersion.begin(), targetVersion.end(), '\t', ' ');
            std::replace(targetVersion.begin(), targetVersion.end(), '\n', ' ');
            out << name << '\t' << apiURL << '\t' << (source.pinned ? "1" : "0") << '\t' << source.unpinnedPosition << '\t' << targetVersion << '\n';
        }
        Mod::get()->setSavedValue("index-sources", out.str());
        Mod::get()->setSavedValue("selected-source", selected);
        Mod::get()->setSavedValue("even-more-enabled", enabled);
        Mod::get()->setSavedValue("unverified-enabled", unverified);
    }

    static void ensureOpenGeodeIndexSource();

    static void load() {
        std::istringstream in(Mod::get()->getSavedValue<std::string>("index-sources", ""));
        std::string line;
        std::unordered_set<std::string> seenEndpoints;
        while (std::getline(in, line)) {
            if (sources.size() >= MAX_SOURCES) break;
            std::istringstream row(line);
            std::string name, apiURL, pin, unpinnedPosition, targetVersion;
            if (!std::getline(row, name, '\t') || !std::getline(row, apiURL, '\t')) continue;
            std::getline(row, pin, '\t');
            std::getline(row, unpinnedPosition, '\t');
            std::getline(row, targetVersion);
            name = trim(name);
            apiURL = normalizeAPIBaseURL(apiURL);
            auto key = apiURL;
            std::transform(key.begin(), key.end(), key.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (!name.empty() && name.size() <= 64 && !apiURL.empty() && seenEndpoints.insert(key).second) {
                int restorePosition = -1;
                if (!unpinnedPosition.empty()) {
                    try { restorePosition = std::stoi(unpinnedPosition); } catch (...) {}
                }
                sources.push_back({name, apiURL, pin == "1", restorePosition, trim(targetVersion)});
            }
        }
        if (sources.empty()) {
            sources.push_back({"Geode Official", "https://api.geode-sdk.org", true, -1});
            selected = 0;
        }
        selected = Mod::get()->getSavedValue<int>("selected-source", 0);
        if (selected < 0 || selected >= static_cast<int>(sources.size())) selected = 0;
        enabled = true;
        unverified = Mod::get()->getSavedValue<bool>("unverified-enabled", false);
        ensureOpenGeodeIndexSource();
    }

    static void ensureOpenGeodeIndexSource() {
        auto selectedURL = selected >= 0 && selected < static_cast<int>(sources.size())
            ? sources[selected].apiURL : std::string{};
        auto official = std::find_if(sources.begin(), sources.end(), [](IndexSource const& source) {
            return source.apiURL == "https://api.geode-sdk.org";
        });
        if (official == sources.end()) sources.insert(sources.begin(), {"Geode Official", "https://api.geode-sdk.org", true, -1});
        auto exists = std::find_if(sources.begin(), sources.end(), [](IndexSource const& source) {
            return source.apiURL == "https://open-geode.ir";
        });
        if (exists == sources.end()) {
            auto insertAt = std::find_if(sources.begin(), sources.end(),
                [](IndexSource const& source) { return !source.pinned; });
            auto position = static_cast<int>(std::distance(sources.begin(), insertAt));
            sources.insert(insertAt, {"Open Geode Index", "https://open-geode.ir", true, position});
        }

        if (!selectedURL.empty()) {
            auto active = std::find_if(sources.begin(), sources.end(),
                [&](IndexSource const& source) { return source.apiURL == selectedURL; });
            if (active != sources.end()) selected = static_cast<int>(std::distance(sources.begin(), active));
        }
        save();
    }

    static bool parseDecimal(std::string_view input, unsigned long long maximum, unsigned long long& value) {
        if (input.empty()) return false;
        value = 0;
        for (unsigned char c : input) {
            if (!std::isdigit(c)) return false;
            auto digit = static_cast<unsigned long long>(c - '0');
            if (value > (maximum - digit) / 10) return false;
            value = value * 10 + digit;
        }
        return true;
    }

    static std::string normalizeAPIBaseURL(std::string url) {
        url = trim(std::move(url));
        constexpr std::string_view prefix = "https://";
        if (url.rfind(prefix, 0) != 0) return {};
        auto tail = url.substr(prefix.size());
        while (!tail.empty() && tail.back() == '/') tail.pop_back();
        if (tail.empty() || tail.find('/') != std::string::npos ||
            tail.find('?') != std::string::npos || tail.find('#') != std::string::npos ||
            tail.find('@') != std::string::npos) return {};

        auto colon = tail.find(':');
        auto host = tail.substr(0, colon);
        if (host.empty() || host.size() > 253) return {};
        std::istringstream labels(host);
        std::string label;
        while (std::getline(labels, label, '.')) {
            if (label.empty() || label.size() > 63 ||
                !std::isalnum(static_cast<unsigned char>(label.front())) ||
                !std::isalnum(static_cast<unsigned char>(label.back()))) return {};
            if (!std::all_of(label.begin(), label.end(), [](unsigned char c) {
                return std::isalnum(c) || c == '-';
            })) return {};
        }
        if (colon != std::string::npos) {
            auto port = tail.substr(colon + 1);
            unsigned long long value = 0;
            if (!parseDecimal(port, 65535, value) || value == 0) return {};
        }
        return std::string(prefix) + tail;
    }

    static bool sourceAlreadyExists(std::string const& apiURL, int except = -1) {
        auto lower = [](std::string value) {
            std::transform(value.begin(), value.end(), value.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return value;
        };
        auto needle = lower(apiURL);
        for (size_t i = 0; i < sources.size(); ++i) {
            if (static_cast<int>(i) != except && lower(sources[i].apiURL) == needle) return true;
        }
        return false;
    }


    static std::string createBackup() {
        std::ostringstream out;
        out << "#EMI_BACKUP_V1\n";
        out << (selected >= 0 && selected < static_cast<int>(sources.size())
            ? sources[selected].apiURL : std::string{}) << '\n';
        out << "enabled=" << (enabled ? "1" : "0") << '\n';
        out << "unverified=" << (unverified ? "1" : "0") << '\n';
        for (auto const& source : sources) {
            auto name = source.name;
            auto url = source.apiURL;
            std::replace(name.begin(), name.end(), '\t', ' ');
            std::replace(name.begin(), name.end(), '\n', ' ');
            std::replace(url.begin(), url.end(), '\t', ' ');
            std::replace(url.begin(), url.end(), '\n', ' ');
            out << name << '\t' << url << '\t' << (source.pinned ? "1" : "0")
                << '\t' << source.unpinnedPosition << '\t' << source.targetGeodeVersion << '\n';
        }
        return out.str();
    }

    static bool parseBackup(std::string const& data, std::vector<IndexSource>& parsed,
        std::string& activeURL, bool& backupEnabled, bool& backupUnverified) {
        std::istringstream input(data);
        std::string line;
        if (!std::getline(input, line) || line != "#EMI_BACKUP_V1") return false;
        if (!std::getline(input, activeURL)) return false;
        if (!activeURL.empty()) {
            auto normalizedActive = normalizeAPIBaseURL(activeURL);
            if (normalizedActive.empty()) return false;
            activeURL = normalizedActive;
        }
        if (!std::getline(input, line) || (line != "enabled=0" && line != "enabled=1")) return false;
        backupEnabled = line == "enabled=1";
        if (!std::getline(input, line) || (line != "unverified=0" && line != "unverified=1")) return false;
        backupUnverified = line == "unverified=1";
        std::unordered_set<std::string> seen;
        while (std::getline(input, line)) {
            if (line.empty()) continue;
            if (parsed.size() >= MAX_SOURCES) return false;
            std::istringstream row(line);
            std::string name, url, pin, position, targetVersion;
            if (!std::getline(row, name, '\t') || !std::getline(row, url, '\t')) return false;
            std::getline(row, pin, '\t');
            std::getline(row, position, '\t');
            std::getline(row, targetVersion);
            name = trim(name);
            url = normalizeAPIBaseURL(url);
            auto key = url;
            std::transform(key.begin(), key.end(), key.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (name.empty() || name.size() > 64 || url.empty() ||
                !seen.insert(key).second || (pin != "0" && pin != "1")) return false;
            int restorePosition = -1;
            if (!position.empty()) {
                try { restorePosition = std::stoi(position); }
                catch (...) { return false; }
            }
            parsed.push_back({name, url, pin == "1", restorePosition, trim(targetVersion)});
        }
        return !parsed.empty();
    }

    static void showSelectedHealth() {
        if (selected < 0 || selected >= static_cast<int>(sources.size())) {
            FLAlertLayer::create("No Selected Index", "Select an index first.", "OK")->show();
            return;
        }
        auto const& source = sources[selected];
        auto report = healthReports.find(source.apiURL);
        if (report == healthReports.end()) {
            FLAlertLayer::create("No Health Report",
                "No health result is available yet. Press Refresh in the index manager to check this source.",
                "OK")->show();
            return;
        }
        auto const& health = report->second;
        FLAlertLayer::create("Health",
            fmt::format("{}: {}  |  HTTP {}  |  {} ms", source.name, health.state,
                health.httpCode == 0 ? "—" : std::to_string(health.httpCode), health.durationMs),
            "OK")->show();
    }

    static void addPreset(std::string const& name, std::string const& url) {
        if (sourceAlreadyExists(url)) {
            FLAlertLayer::create("Already Added", fmt::format("{} is already in your index list.", name), "OK")->show();
            return;
        }
        if (sources.size() >= MAX_SOURCES) {
            FLAlertLayer::create("Index Limit", "You can store up to 32 index sources. Remove one before adding a preset.", "OK")->show();
            return;
        }
        sources.push_back({name, url, false, -1});
        save();
        FLAlertLayer::create("Preset Added",
            fmt::format("{} was added. Press Refresh to show it in the manager.", name),
            "OK")->show();
    }

    static void copyActiveURL() {
        if (selected < 0 || selected >= static_cast<int>(sources.size())) {
            FLAlertLayer::create("No Active Index", "There is no selected index URL to copy.", "OK")->show();
            return;
        }
        if (utils::clipboard::write(sources[selected].apiURL)) {
            FLAlertLayer::create("Copied", "The selected index API URL was copied to your clipboard.", "OK")->show();
        } else {
            FLAlertLayer::create("Clipboard Error", "Geode could not write to the system clipboard.", "OK")->show();
        }
    }

    static void openActiveAPI() {
        if (selected < 0 || selected >= static_cast<int>(sources.size())) {
            FLAlertLayer::create("No Active Index", "There is no selected index to open.", "OK")->show();
            return;
        }
        utils::web::openLinkInBrowser(sources[selected].apiURL);
    }

    static void exportBackup() {
        if (utils::clipboard::write(createBackup())) {
            FLAlertLayer::create("Backup Copied",
                "Your index list, pin order, selected source, and EMI filter toggles were copied as a portable backup. Keep this text somewhere safe.",
                "OK")->show();
        } else {
            FLAlertLayer::create("Clipboard Error", "Geode could not write the backup to the system clipboard.", "OK")->show();
        }
    }

    static void restoreBackup() {
        auto data = utils::clipboard::read();
        std::vector<IndexSource> imported;
        std::string importedActive;
        bool importedEnabled = false;
        bool importedUnverified = false;
        if (!parseBackup(data, imported, importedActive, importedEnabled, importedUnverified)) {
            FLAlertLayer::create("Invalid Backup",
                "The clipboard does not contain a valid EMI backup (v1), or it contains duplicate/invalid sources. Copy a backup created by EMI and try again.",
                "OK")->show();
            return;
        }
        createQuickPopup(
            "Restore Index Backup",
            fmt::format("Found {} valid index source(s). Choose Merge to add missing sources while keeping your current list, or Replace to restore the backup exactly.", imported.size()),
            "Merge", "Replace",
            [imported = std::move(imported), importedActive, importedEnabled, importedUnverified]
            (FLAlertLayer*, bool replace) mutable {
                auto currentActive = selected >= 0 && selected < static_cast<int>(sources.size())
                    ? sources[selected].apiURL : std::string{};
                if (replace) {
                    sources = std::move(imported);
                    enabled = importedEnabled;
                    unverified = importedUnverified;
                    auto active = std::find_if(sources.begin(), sources.end(),
                        [&](IndexSource const& item) { return item.apiURL == importedActive; });
                    selected = active == sources.end() ? 0
                        : static_cast<int>(std::distance(sources.begin(), active));
                } else {
                    size_t added = 0;
                    for (auto const& item : imported) {
                        if (sources.size() >= MAX_SOURCES) break;
                        if (sourceAlreadyExists(item.apiURL)) continue;
                        if (item.pinned) {
                            auto firstUnpinned = std::find_if(sources.begin(), sources.end(),
                                [](IndexSource const& source) { return !source.pinned; });
                            sources.insert(firstUnpinned, item);
                        } else {
                            sources.push_back(item);
                        }
                        ++added;
                    }
                    auto active = std::find_if(sources.begin(), sources.end(),
                        [&](IndexSource const& item) { return item.apiURL == currentActive; });
                    selected = active == sources.end() ? 0
                        : static_cast<int>(std::distance(sources.begin(), active));
                    if (added == 0) {
                        FLAlertLayer::create("Nothing Imported",
                            "Every source in this backup is already present, or the 32-source limit has been reached.",
                            "OK")->show();
                        return;
                    }
                }
                save();
                FLAlertLayer::create("Backup Restored",
                    "The backup has been applied. Press Refresh in the index manager to update the list.",
                    "OK")->show();
            }
        );
    }


    static matjson::Value createBackupJSON() {
        matjson::Value entries = matjson::Value::array();
        for (auto const& source : sources) {
            entries.push(matjson::makeObject({
                {"name", source.name},
                {"apiURL", source.apiURL},
                {"pinned", source.pinned},
                {"unpinnedPosition", source.unpinnedPosition},
                {"targetGeodeVersion", source.targetGeodeVersion}
            }));
        }
        auto activeURL = selected >= 0 && selected < static_cast<int>(sources.size())
            ? sources[selected].apiURL : std::string{};
        return matjson::makeObject({
            {"format", "emi-index-backup"},
            {"version", 1},
            {"selectedURL", activeURL},
            {"unverified", unverified},
            {"useGeodeOfficial", Mod::get()->getSettingValue<bool>("use-geode-official")},
            {"settings", matjson::makeObject({
                {"check-index-health", Mod::get()->getSettingValue<bool>("check-index-health")},
                {"show-status-labels", Mod::get()->getSettingValue<bool>("show-status-labels")},
                {"health-check-timeout", Mod::get()->getSettingValue<int>("health-check-timeout")},
                {"quick-access-button", Mod::get()->getSettingValue<bool>("quick-access-button")},
                {"developer-mode", Mod::get()->getSettingValue<bool>("developer-mode")},
                {"confirm-index-delete", Mod::get()->getSettingValue<bool>("confirm-index-delete")}
            })},
            {"sources", std::move(entries)}
        });
    }

    static void exportBackupToFile() {
        file::FilePickOptions options;
        options.defaultPath = asp::fs::Path("EMI-indexes.json");
        options.filters.push_back({"EMI Index Backup", {"*.json"}});
        async::spawn(
            file::pick(file::PickMode::SaveFile, std::move(options)),
            [](file::PickResult result) {
                if (!result) {
                    FLAlertLayer::create("Export Failed", "The save dialog could not be opened.", "OK")->show();
                    return;
                }
                auto path = result.unwrap();
                if (!path) return;
                auto written = file::writeStringSafe(*path, createBackupJSON().dump());
                if (!written) {
                    FLAlertLayer::create("Export Failed", fmt::format("Could not write the JSON backup: {}", written.unwrapErr()), "OK")->show();
                    return;
                }
                FLAlertLayer::create("Export Complete", "Your index list, selected index, pin order and EMI settings were saved as a JSON file.", "OK")->show();
            }
        );
    }

    static void importBackupFromFile() {
        file::FilePickOptions options;
        options.filters.push_back({"EMI Index Backup", {"*.json"}});
        async::spawn(
            file::pick(file::PickMode::OpenFile, std::move(options)),
            [](file::PickResult result) {
                if (!result) {
                    FLAlertLayer::create("Import Failed", "The open dialog could not be opened.", "OK")->show();
                    return;
                }
                auto path = result.unwrap();
                if (!path) return;
                auto contents = file::readString(*path);
                if (!contents) {
                    FLAlertLayer::create("Import Failed", fmt::format("Could not read the selected file: {}", contents.unwrapErr()), "OK")->show();
                    return;
                }
                auto parsed = matjson::parse(contents.unwrap());
                if (!parsed || !parsed.unwrap().isObject()) {
                    FLAlertLayer::create("Invalid JSON", "The selected file is not a valid EMI JSON backup.", "OK")->show();
                    return;
                }
                auto data = parsed.unwrap();
                if (data["format"].asString().unwrapOr("") != "emi-index-backup" ||
                    data["version"].asInt().unwrapOr(0) != 1 ||
                    !data["sources"].isArray()) {
                    FLAlertLayer::create("Unsupported Backup", "This JSON file is not a supported EMI index backup.", "OK")->show();
                    return;
                }
                std::vector<IndexSource> imported;
                std::unordered_set<std::string> seen;
                auto const& array = data["sources"].asArray().unwrap();
                if (array.empty() || array.size() > MAX_SOURCES) {
                    FLAlertLayer::create("Invalid Backup", "The backup must contain between 1 and 32 index sources.", "OK")->show();
                    return;
                }
                for (auto const& entry : array) {
                    auto name = trim(entry["name"].asString().unwrapOr(""));
                    auto url = normalizeAPIBaseURL(entry["apiURL"].asString().unwrapOr(""));
                    auto pinned = entry["pinned"].asBool().unwrapOr(false);
                    auto position = static_cast<int>(entry["unpinnedPosition"].asInt().unwrapOr(-1));
                    auto targetVersion = trim(entry["targetGeodeVersion"].asString().unwrapOr(""));
                    if (!targetVersion.empty() && targetVersion.front() == 'v') targetVersion.erase(targetVersion.begin());
                    auto firstDot = targetVersion.find('.');
                    auto secondDot = firstDot == std::string::npos ? std::string::npos : targetVersion.find('.', firstDot + 1);
                    bool validTarget = targetVersion.empty() || (firstDot != std::string::npos && secondDot != std::string::npos && targetVersion.find('.', secondDot + 1) == std::string::npos && targetVersion.substr(0, firstDot) == "6" && firstDot > 0 && secondDot > firstDot + 1 && secondDot + 1 < targetVersion.size());
                    if (validTarget && !targetVersion.empty()) for (size_t i = 0; i < targetVersion.size(); ++i) if (i != firstDot && i != secondDot && !std::isdigit(static_cast<unsigned char>(targetVersion[i]))) validTarget = false;
                    if (!validTarget) {
                        FLAlertLayer::create("Invalid Backup", "The JSON contains an invalid per-index Geode target version. Nothing was imported.", "OK")->show();
                        return;
                    }
                    auto key = url;
                    std::transform(key.begin(), key.end(), key.begin(),
                        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    if (name.empty() || name.size() > 64 || url.empty() || !seen.insert(key).second) {
                        FLAlertLayer::create("Invalid Backup", "The JSON contains an invalid or duplicate index entry. Nothing was imported.", "OK")->show();
                        return;
                    }
                    imported.push_back({name, url, pinned, position, targetVersion});
                }
                auto activeURL = normalizeAPIBaseURL(data["selectedURL"].asString().unwrapOr(""));
                bool importedUnverified = data["unverified"].asBool().unwrapOr(false);
                bool importedOfficialLock = data["useGeodeOfficial"].asBool().unwrapOr(false);
                auto backupSettings = data["settings"];
                bool importedCheckHealth = backupSettings["check-index-health"].asBool().unwrapOr(Mod::get()->getSettingValue<bool>("check-index-health"));
                bool importedStatusLabels = backupSettings["show-status-labels"].asBool().unwrapOr(Mod::get()->getSettingValue<bool>("show-status-labels"));
                int importedHealthTimeout = static_cast<int>(backupSettings["health-check-timeout"].asInt().unwrapOr(Mod::get()->getSettingValue<int>("health-check-timeout")));
                bool importedQuickAccess = backupSettings["quick-access-button"].asBool().unwrapOr(Mod::get()->getSettingValue<bool>("quick-access-button"));
                bool importedDeveloperMode = backupSettings["developer-mode"].asBool().unwrapOr(Mod::get()->getSettingValue<bool>("developer-mode"));
                bool importedConfirmDelete = backupSettings["confirm-index-delete"].asBool().unwrapOr(Mod::get()->getSettingValue<bool>("confirm-index-delete"));
                importedHealthTimeout = std::clamp(importedHealthTimeout, 2, 12);
                createQuickPopup(
                    "Import Index Backup",
                    fmt::format("Found {} valid index source(s). Merge adds missing indexes; Replace overwrites the current list and settings.", imported.size()),
                    "Merge", "Replace",
                    [imported = std::move(imported), activeURL, importedUnverified, importedOfficialLock,
                     importedCheckHealth, importedStatusLabels, importedHealthTimeout, importedQuickAccess,
                     importedDeveloperMode, importedConfirmDelete](FLAlertLayer*, bool replace) mutable {
                        auto currentURL = selected >= 0 && selected < static_cast<int>(sources.size())
                            ? sources[selected].apiURL : std::string{};
                        if (replace) {
                            sources = std::move(imported);
                            unverified = importedUnverified;
                            Mod::get()->setSettingValue("use-geode-official", importedOfficialLock);
                            Mod::get()->setSettingValue("check-index-health", importedCheckHealth);
                            Mod::get()->setSettingValue("show-status-labels", importedStatusLabels);
                            Mod::get()->setSettingValue("health-check-timeout", importedHealthTimeout);
                            Mod::get()->setSettingValue("quick-access-button", importedQuickAccess);
                            Mod::get()->setSettingValue("developer-mode", importedDeveloperMode);
                            Mod::get()->setSettingValue("confirm-index-delete", importedConfirmDelete);
                            auto active = std::find_if(sources.begin(), sources.end(),
                                [&](IndexSource const& item) { return item.apiURL == activeURL; });
                            selected = active == sources.end() ? 0 : static_cast<int>(std::distance(sources.begin(), active));
                        } else {
                            size_t added = 0;
                            for (auto const& item : imported) {
                                if (sources.size() >= MAX_SOURCES) break;
                                if (sourceAlreadyExists(item.apiURL)) continue;
                                if (item.pinned) {
                                    auto firstUnpinned = std::find_if(sources.begin(), sources.end(),
                                        [](IndexSource const& source) { return !source.pinned; });
                                    sources.insert(firstUnpinned, item);
                                } else sources.push_back(item);
                                ++added;
                            }
                            auto active = std::find_if(sources.begin(), sources.end(),
                                [&](IndexSource const& item) { return item.apiURL == currentURL; });
                            selected = active == sources.end() ? 0 : static_cast<int>(std::distance(sources.begin(), active));
                            if (added == 0) {
                                FLAlertLayer::create("Nothing Imported", "Every index is already present or the 32-index limit has been reached.", "OK")->show();
                                return;
                            }
                        }
                        ensureOpenGeodeIndexSource();
                        save();
                        FLAlertLayer::create("Import Complete", "The JSON backup has been imported. Refresh the manager if the list does not update immediately.", "OK")->show();
                    }
                );
            }
        );
    }

    class SourceEditorPopup : public Popup {
        TextInput* m_name = nullptr;
        TextInput* m_repo = nullptr;
        TextInput* m_priority = nullptr;
        int m_editIndex = -1;
        std::function<void()> m_onSaved;
        std::string m_originalName;
        std::string m_originalRepo;
        std::string m_originalPriority;
        TextInput* m_targetVersion = nullptr;
        std::string m_originalTargetVersion;
        bool m_allowClose = false;

        bool init(int editIndex, std::function<void()> onSaved) {
            if (!Popup::init(330.f, 285.f)) return false;
            m_editIndex = editIndex;
            m_onSaved = std::move(onSaved);
            bool editing = editIndex >= 0 && editIndex < static_cast<int>(sources.size());
            setTitle(editing ? "Edit Index" : "Add Index");
            auto center = m_mainLayer->getContentWidth() / 2.f;

            m_name = TextInput::create(270.f, "Display name");
            m_name->setLabel("Name:");
            m_name->getCaptionLabel()->setFont("goldFont.fnt");
            m_name->setMaxCharCount(64);
            m_name->setPosition({center, 220.f});
            m_mainLayer->addChild(m_name);

            m_repo = TextInput::create(270.f, "https://index.example.com");
            m_repo->setLabel("API URL:");
            m_repo->getCaptionLabel()->setFont("goldFont.fnt");
            m_repo->setCommonFilter(CommonFilter::Text);
            m_repo->setMaxCharCount(256);
            m_repo->setPosition({center, 160.f});
            m_mainLayer->addChild(m_repo);

            m_priority = TextInput::create(90.f, "1");
            m_priority->setLabel("Priority:");
            m_priority->getCaptionLabel()->setFont("goldFont.fnt");
            m_priority->setCommonFilter(CommonFilter::Uint);
            m_priority->setPosition({center - 90.f, 40.f});
            m_mainLayer->addChild(m_priority);

            m_targetVersion = TextInput::create(270.f, "6.1.0 (blank = automatic)");
            m_targetVersion->setLabel("Target Geode:");
            m_targetVersion->getCaptionLabel()->setFont("goldFont.fnt");
            m_targetVersion->setCommonFilter(CommonFilter::Text);
            m_targetVersion->setMaxCharCount(24);
            m_targetVersion->setPosition({center, 100.f});
            m_mainLayer->addChild(m_targetVersion);

            if (editing) {
                m_name->setString(sources[editIndex].name);
                m_repo->setString(sources[editIndex].apiURL);
                m_priority->setString(std::to_string(editIndex + 1));
                m_targetVersion->setString(sources[editIndex].targetGeodeVersion);
            } else {
                m_priority->setString(std::to_string(sources.size() + 1));
                m_targetVersion->setString(Loader::get()->getVersion().toNonVString());
            }
            m_originalName = m_name->getString();
            m_originalRepo = m_repo->getString();
            m_originalPriority = m_priority->getString();
            m_originalTargetVersion = m_targetVersion->getString();

            auto menu = CCMenu::create();
            menu->setPosition({center + 65.f, 40.f});
            menu->setLayout(RowLayout::create()->setGap(8.f));

            auto cancel = CCMenuItemExt::createSpriteExtra(
                ButtonSprite::create("Cancel", "goldFont.fnt", "GJ_button_01.png", .55f),
                [this](auto) { onClose(nullptr); }
            );
            auto saveBtn = CCMenuItemExt::createSpriteExtra(
                ButtonSprite::create("Save", "goldFont.fnt", "GJ_button_01.png", .55f),
                [this](auto) { this->saveSource(); }
            );
            menu->addChild(cancel);
            menu->addChild(saveBtn);
            menu->updateLayout();
            m_mainLayer->addChild(menu);
            return true;
        }

        void saveSource() {
            auto name = trim(m_name->getString());
            auto apiURL = normalizeAPIBaseURL(m_repo->getString());
            auto priorityText = trim(m_priority->getString());
            auto targetVersion = trim(m_targetVersion->getString());
            if (!targetVersion.empty() && targetVersion.front() == 'v') targetVersion.erase(targetVersion.begin());
            auto validSixVersion = [](std::string const& value) {
                auto first = value.find('.');
                auto second = first == std::string::npos ? std::string::npos : value.find('.', first + 1);
                if (first == std::string::npos || second == std::string::npos || value.find('.', second + 1) != std::string::npos || value.substr(0, first) != "6") return false;
                for (size_t i = 0; i < value.size(); ++i) if (i != first && i != second && !std::isdigit(static_cast<unsigned char>(value[i]))) return false;
                return first > 0 && second > first + 1 && second + 1 < value.size();
            };
            if (!targetVersion.empty() && !validSixVersion(targetVersion)) {
                FLAlertLayer::create("Invalid Target Version", "Enter a valid Geode 6.x version such as 6.1.0, or leave it blank to use the installed version.", "OK")->show();
                return;
            }
            if (name.empty() || name.size() > 64 || apiURL.empty()) {
                FLAlertLayer::create("Invalid Index", "Enter a display name (1–64 characters) and an HTTPS index API base URL, such as https://index.example.com.", "OK")->show();
                return;
            }
            if (m_editIndex < 0 && sources.size() >= MAX_SOURCES) {
                FLAlertLayer::create("Index Limit", "You can store up to 32 index sources. Remove one before adding another.", "OK")->show();
                return;
            }
            if (sourceAlreadyExists(apiURL, m_editIndex)) {
                FLAlertLayer::create("Duplicate Index", "That API endpoint is already in your index list.", "OK")->show();
                return;
            }
            int priority = static_cast<int>(sources.size()) + 1;
            if (!priorityText.empty()) {
                unsigned long long parsedPriority = 0;
                if (!parseDecimal(priorityText, 2147483647ULL, parsedPriority)) {
                    FLAlertLayer::create("Invalid Priority", "Priority must be a non-negative whole number.", "OK")->show();
                    return;
                }
                priority = static_cast<int>(parsedPriority);
            }
            int pinnedCount = static_cast<int>(std::count_if(
                sources.begin(), sources.end(),
                [](IndexSource const& item) { return item.pinned; }
            ));
            bool editingPinned = m_editIndex >= 0 &&
                m_editIndex < static_cast<int>(sources.size()) &&
                sources[m_editIndex].pinned;
            int minPriority = editingPinned ? 1 : pinnedCount + 1;
            int maxPriority = editingPinned ? pinnedCount : static_cast<int>(sources.size()) + (m_editIndex < 0 ? 1 : 0);
            priority = std::clamp(priority, minPriority, std::max(minPriority, maxPriority));

            if (m_editIndex >= 0 && m_editIndex < static_cast<int>(sources.size())) {
                auto previousURL = sources[m_editIndex].apiURL;
                if (previousURL != apiURL) healthReports.erase(previousURL);
                sources[m_editIndex].name = name;
                sources[m_editIndex].apiURL = apiURL;
                sources[m_editIndex].targetGeodeVersion = targetVersion;
                auto source = sources[m_editIndex];
                sources.erase(sources.begin() + m_editIndex);
                sources.insert(sources.begin() + (priority - 1), source);
                if (selected == m_editIndex) selected = priority - 1;
                else if (selected > m_editIndex && selected < priority) --selected;
                else if (selected < m_editIndex && selected >= priority - 1) ++selected;
            } else {
                sources.insert(sources.begin() + (priority - 1), {name, apiURL, false, -1, targetVersion});
                if (sources.size() == 1) selected = 0;
                else if (selected >= priority - 1) ++selected;
            }
            save();
            m_allowClose = true;
            onClose(nullptr);
        }

        void onClose(CCObject* sender) override {
            if (m_allowClose || !m_name || !m_repo || !m_priority) {
                Popup::onClose(sender);
                if (m_onSaved) m_onSaved();
                return;
            }
            bool changed = m_name->getString() != m_originalName ||
                m_repo->getString() != m_originalRepo ||
                m_priority->getString() != m_originalPriority ||
                m_targetVersion->getString() != m_originalTargetVersion;
            if (!changed) {
                Popup::onClose(sender);
                if (m_onSaved) m_onSaved();
                return;
            }
            createQuickPopup(
                "Unsaved Changes",
                "You have unsaved changes. Do you want to keep editing or discard them?",
                "Keep Editing", "Discard",
                [this](FLAlertLayer*, bool discard) {
                    if (!discard) return;
                    m_allowClose = true;
                    onClose(nullptr);
                }
            );
        }

    public:
        static SourceEditorPopup* create(int editIndex, std::function<void()> onSaved) {
            auto ret = new SourceEditorPopup();
            if (ret && ret->init(editIndex, std::move(onSaved))) {
                ret->autorelease();
                return ret;
            }
            delete ret;
            return nullptr;
        }
    };


    static std::string buildDiagnosticsReport() {
        std::ostringstream out;
        out << "Even More Indexes diagnostics\n";
        out << "Use Geode Official: " << (Mod::get()->getSettingValue<bool>("use-geode-official") ? "yes" : "no") << "\n";
        out << "Unverified mods: " << (unverified ? "enabled" : "disabled") << "\n";
        out << "Health checks: " << (Mod::get()->getSettingValue<bool>("check-index-health") ? "enabled" : "disabled") << "\n";
        out << "Sources: " << sources.size() << "/" << MAX_SOURCES << "\n";
        for (size_t i = 0; i < sources.size(); ++i) {
            auto const& source = sources[i];
            auto report = healthReports.find(source.apiURL);
            out << (i == static_cast<size_t>(selected) ? "* " : "  ");
            out << (i + 1) << ". " << source.name << " | " << source.apiURL;
            out << " | " << (source.pinned ? "pinned" : "unpinned");
            if (report != healthReports.end()) {
                out << " | " << report->second.state
                    << " | HTTP " << report->second.httpCode
                    << " | " << report->second.durationMs << " ms";
                if (!report->second.detail.empty()) out << " | " << report->second.detail;
            } else {
                out << " | not checked";
            }
            out << "\n";
        }
        return out.str();
    }

    static void copyDiagnosticsReport() {
        if (utils::clipboard::write(buildDiagnosticsReport())) {
            FLAlertLayer::create("Diagnostics Copied",
                "A diagnostic report containing your source list, routing toggles, health results, response codes, and timings was copied. Review it before sharing; it includes your index URLs.",
                "OK")->show();
        } else {
            FLAlertLayer::create("Clipboard Error",
                "Geode could not write the diagnostic report to the system clipboard.", "OK")->show();
        }
    }

    static void exportDiagnosticsToFile() {
        file::FilePickOptions options;
        options.defaultPath = asp::fs::Path("EMI-diagnostics.txt");
        options.filters.push_back({"EMI Diagnostic Report", {"*.txt", "*.log"}});
        async::spawn(
            file::pick(file::PickMode::SaveFile, std::move(options)),
            [](file::PickResult result) {
                if (!result) {
                    FLAlertLayer::create("Diagnostics Export Failed", "The save dialog could not be opened.", "OK")->show();
                    return;
                }
                auto path = result.unwrap();
                if (!path) return;
                auto written = file::writeStringSafe(*path, buildDiagnosticsReport());
                if (!written) {
                    FLAlertLayer::create("Diagnostics Export Failed",
                        fmt::format("Could not write the diagnostic report: {}", written.unwrapErr()), "OK")->show();
                    return;
                }
                FLAlertLayer::create("Diagnostics Exported",
                    "The diagnostic report was saved as a plain-text .txt file. It includes index URLs and connection details; review it before sharing.",
                    "OK")->show();
            }
        );
    }

    static void removeUnavailableSources() {
        std::vector<std::string> unavailable;
        for (auto const& source : sources) {
            auto report = healthReports.find(source.apiURL);
            if (report != healthReports.end() &&
                (report->second.state == "Offline" || report->second.state == "Invalid")) {
                unavailable.push_back(source.apiURL);
            }
        }
        if (unavailable.empty()) {
            FLAlertLayer::create("Nothing to Clean Up",
                "No sources have a confirmed Offline or Invalid health result. Run Refresh first to update health results.",
                "OK")->show();
            return;
        }
        createQuickPopup(
            "Remove Unavailable Indexes",
            fmt::format("Remove {} source(s) marked Offline or Invalid? Partial and unchecked sources will be kept. This cannot be undone except by re-adding the URLs or restoring a backup.", unavailable.size()),
            "Cancel", "Remove",
            [unavailable](FLAlertLayer*, bool confirmed) {
                if (!confirmed) return;
                auto activeURL = selected >= 0 && selected < static_cast<int>(sources.size())
                    ? sources[selected].apiURL : std::string{};
                sources.erase(std::remove_if(sources.begin(), sources.end(),
                    [&](IndexSource const& source) {
                        bool remove = std::find(unavailable.begin(), unavailable.end(), source.apiURL) != unavailable.end();
                        if (remove) healthReports.erase(source.apiURL);
                        return remove;
                    }), sources.end());
                if (sources.empty()) {
                    sources.push_back({"Geode Official", "https://api.geode-sdk.org", true, -1});
                }
                auto active = std::find_if(sources.begin(), sources.end(),
                    [&](IndexSource const& source) { return source.apiURL == activeURL; });
                selected = active == sources.end() ? 0
                    : static_cast<int>(std::distance(sources.begin(), active));
                save();
                FLAlertLayer::create("Cleanup Complete",
                    fmt::format("Removed {} unavailable source(s). Your active source was preserved when possible.", unavailable.size()),
                    "OK")->show();
            }
        );
    }

    static void copySelectedSource() {
        if (selected < 0 || selected >= static_cast<int>(sources.size())) {
            FLAlertLayer::create("No Selected Index", "Select an index first.", "OK")->show();
            return;
        }
        auto const& source = sources[selected];
        auto payload = fmt::format("EMI-SOURCE-v1\n{}\n{}", source.name, source.apiURL);
        if (utils::clipboard::write(payload)) {
            FLAlertLayer::create("Source Copied",
                "The selected source's display name and API origin were copied in EMI's share format. On another device, use Import Clipboard URL in Index Tools to add it.",
                "OK")->show();
        } else {
            FLAlertLayer::create("Clipboard Error",
                "Geode could not write the selected source to the clipboard.", "OK")->show();
        }
    }

    static void addSourceFromClipboard() {
        auto raw = trim(utils::clipboard::read());
        std::string importedName;
        std::string apiURL;
        constexpr std::string_view sharePrefix = "EMI-SOURCE-v1\n";
        if (raw.rfind(sharePrefix, 0) == 0) {
            auto remainder = raw.substr(sharePrefix.size());
            auto separator = remainder.find('\n');
            if (separator != std::string::npos) {
                importedName = trim(remainder.substr(0, separator));
                apiURL = normalizeAPIBaseURL(trim(remainder.substr(separator + 1)));
            }
        } else {
            apiURL = normalizeAPIBaseURL(raw);
        }
        if (apiURL.empty() || (!importedName.empty() && importedName.size() > 64)) {
            FLAlertLayer::create("Invalid Clipboard URL",
                "Copy a plain HTTPS API origin such as https://index.example.com, then try again. Website paths and repository URLs are not accepted.",
                "OK")->show();
            return;
        }
        if (sourceAlreadyExists(apiURL)) {
            FLAlertLayer::create("Already Added",
                "That API origin is already in your index list.", "OK")->show();
            return;
        }
        if (sources.size() >= MAX_SOURCES) {
            FLAlertLayer::create("Index Limit",
                "You can store up to 32 sources. Remove one before importing another.", "OK")->show();
            return;
        }
        auto name = importedName;
        if (name.empty()) {
            name = apiURL.substr(std::string("https://").size());
            if (name.rfind("www.", 0) == 0) name.erase(0, 4);
            if (name.size() > 64) name.resize(64);
        }
        sources.push_back({name, apiURL, false, -1});
        save();
        FLAlertLayer::create("Index Imported",
            fmt::format("{} was added from your clipboard. You can rename it with Edit.", name),
            "OK")->show();
    }

    static void sortSourcesAlphabetically() {
        auto activeURL = selected >= 0 && selected < static_cast<int>(sources.size())
            ? sources[selected].apiURL : std::string{};
        auto lower = [](std::string value) {
            std::transform(value.begin(), value.end(), value.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return value;
        };
        std::stable_sort(sources.begin(), sources.end(),
            [&](IndexSource const& a, IndexSource const& b) {
                if (a.pinned != b.pinned) return a.pinned;
                return lower(a.name) < lower(b.name);
            });
        auto active = std::find_if(sources.begin(), sources.end(),
            [&](IndexSource const& item) { return item.apiURL == activeURL; });
        selected = active == sources.end() ? 0
            : static_cast<int>(std::distance(sources.begin(), active));
        save();
        FLAlertLayer::create("Indexes Sorted",
            "Sources were sorted A-Z inside their pinned and unpinned groups. The active source was preserved.",
            "OK")->show();
    }

    static void pinOnlineSources() {
        auto activeURL = selected >= 0 && selected < static_cast<int>(sources.size())
            ? sources[selected].apiURL : std::string{};
        std::vector<IndexSource> pinned, newlyPinned, unpinned;
        size_t count = 0;
        for (size_t i = 0; i < sources.size(); ++i) {
            auto source = sources[i];
            if (source.pinned) {
                pinned.push_back(std::move(source));
                continue;
            }
            auto report = healthReports.find(source.apiURL);
            if (report != healthReports.end() && report->second.state == "Online") {
                source.pinned = true;
                source.unpinnedPosition = static_cast<int>(i);
                newlyPinned.push_back(std::move(source));
                ++count;
            } else {
                unpinned.push_back(std::move(source));
            }
        }
        if (count == 0) {
            FLAlertLayer::create("No Online Sources",
                "No currently unpinned source has a confirmed Online health result. Refresh the manager and try again.",
                "OK")->show();
            return;
        }
        sources.clear();
        sources.insert(sources.end(), pinned.begin(), pinned.end());
        sources.insert(sources.end(), newlyPinned.begin(), newlyPinned.end());
        sources.insert(sources.end(), unpinned.begin(), unpinned.end());
        auto active = std::find_if(sources.begin(), sources.end(),
            [&](IndexSource const& item) { return item.apiURL == activeURL; });
        selected = active == sources.end() ? 0
            : static_cast<int>(std::distance(sources.begin(), active));
        save();
        FLAlertLayer::create("Online Sources Pinned",
            fmt::format("Pinned {} online source(s). Existing pinned sources kept their priority.", count),
            "OK")->show();
    }

    static void sortSourcesByHealth() {
        auto activeURL = selected >= 0 && selected < static_cast<int>(sources.size())
            ? sources[selected].apiURL : std::string{};
        auto rank = [](IndexSource const& source) {
            auto it = healthReports.find(source.apiURL);
            if (it == healthReports.end()) return 4;
            if (it->second.state == "Online") return 0;
            if (it->second.state == "Partial") return 1;
            if (it->second.state == "Offline") return 2;
            if (it->second.state == "Invalid") return 3;
            return 4;
        };
        std::stable_sort(sources.begin(), sources.end(),
            [&](IndexSource const& a, IndexSource const& b) {
                if (a.pinned != b.pinned) return a.pinned;
                return rank(a) < rank(b);
            });
        auto active = std::find_if(sources.begin(), sources.end(),
            [&](IndexSource const& item) { return item.apiURL == activeURL; });
        selected = active == sources.end() ? 0
            : static_cast<int>(std::distance(sources.begin(), active));
        save();
        FLAlertLayer::create("Sorted by Health",
            "Sources are now ordered Online, Partial, Offline, Invalid, then unchecked within their pinned and unpinned groups. The active source was preserved.",
            "OK")->show();
    }

    static void pinSelectedSource(bool shouldPin) {
        if (selected < 0 || selected >= static_cast<int>(sources.size())) return;
        auto& current = sources[selected];
        if (current.pinned == shouldPin) {
            FLAlertLayer::create(shouldPin ? "Already Pinned" : "Already Unpinned",
                "The selected source already has that pin state.", "OK")->show();
            return;
        }
        auto source = current;
        auto activeURL = source.apiURL;
        int oldIndex = selected;
        sources.erase(sources.begin() + oldIndex);
        if (shouldPin) {
            source.unpinnedPosition = oldIndex;
            source.pinned = true;
            auto firstUnpinned = std::find_if(sources.begin(), sources.end(),
                [](IndexSource const& item) { return !item.pinned; });
            sources.insert(firstUnpinned, source);
        } else {
            source.pinned = false;
            auto firstUnpinned = std::find_if(sources.begin(), sources.end(),
                [](IndexSource const& item) { return !item.pinned; });
            int pinnedCount = static_cast<int>(std::distance(sources.begin(), firstUnpinned));
            int restoreAt = std::clamp(source.unpinnedPosition, pinnedCount,
                static_cast<int>(sources.size()));
            source.unpinnedPosition = -1;
            sources.insert(sources.begin() + restoreAt, source);
        }
        auto active = std::find_if(sources.begin(), sources.end(),
            [&](IndexSource const& item) { return item.apiURL == activeURL; });
        selected = active == sources.end() ? 0
            : static_cast<int>(std::distance(sources.begin(), active));
        save();
        FLAlertLayer::create(shouldPin ? "Source Pinned" : "Source Unpinned",
            shouldPin ? "The selected source was moved to the end of the pinned group."
                      : "The selected source was returned to its saved unpinned position.",
            "OK")->show();
    }

    static void moveSelectedToGroupTop() {
        if (selected < 0 || selected >= static_cast<int>(sources.size())) return;
        int groupStart = selected;
        while (groupStart > 0 &&
            sources[groupStart - 1].pinned == sources[selected].pinned) {
            --groupStart;
        }
        if (groupStart == selected) {
            FLAlertLayer::create("Already at Top",
                "The selected source is already first in its priority group.", "OK")->show();
            return;
        }
        auto source = sources[selected];
        sources.erase(sources.begin() + selected);
        sources.insert(sources.begin() + groupStart, source);
        selected = groupStart;
        save();
        FLAlertLayer::create("Priority Updated",
            "The selected source is now first in its pinned or unpinned group.", "OK")->show();
    }

    static void unpinAllSources() {
        size_t count = 0;
        for (auto& source : sources) {
            if (source.pinned) ++count;
            source.pinned = false;
            source.unpinnedPosition = -1;
        }
        save();
        FLAlertLayer::create("Pins Cleared",
            fmt::format("Removed pin priority from {} source(s). Their current order was kept.", count),
            "OK")->show();
    }

    static void enableSelectedSource() {
        if (selected < 0 || selected >= static_cast<int>(sources.size())) {
            FLAlertLayer::create("No Selected Index", "Select an index first.", "OK")->show();
            return;
        }
        enabled = true;
        save();
        FLAlertLayer::create("Custom Routing Enabled",
            fmt::format("{} is now the active custom index. The Custom toggle is enabled.", sources[selected].name),
            "OK")->show();
    }

    static void disableCustomRouting() {
        enabled = false;
        save();
        FLAlertLayer::create("Custom Routing Disabled",
            "EMI's Custom toggle is now off. Geode's normal official index routing will be used; your selected source and list are unchanged.",
            "OK")->show();
    }

    static void selectOfficialSource() {
        constexpr char const* officialURL = "https://api.geode-sdk.org";
        auto found = std::find_if(sources.begin(), sources.end(),
            [](IndexSource const& item) { return item.apiURL == officialURL; });
        if (found == sources.end()) {
            if (sources.size() >= MAX_SOURCES) {
                FLAlertLayer::create("Index Limit",
                    "There is no room to add Geode Official. Remove a source first.", "OK")->show();
                return;
            }
            sources.insert(sources.begin(), {"Geode Official", officialURL, true, -1});
            found = sources.begin();
        }
        selected = static_cast<int>(std::distance(sources.begin(), found));
        enabled = true;
        save();
        FLAlertLayer::create("Geode Official Selected",
            "Geode Official is now selected and Custom routing has been enabled.", "OK")->show();
    }

    class UnsupportedPlatformPopup : public Popup {
        bool init() {
            if (!Popup::init(360.f, 190.f)) return false;
            setTitle("Platform Testing Notice");

            auto leftMark = CCSprite::createWithSpriteFrameName("exMark_001.png");
            auto rightMark = CCSprite::createWithSpriteFrameName("exMark_001.png");
            if (leftMark) {
                leftMark->setScale(.58f);
                leftMark->setPosition({45.f, 112.f});
                m_mainLayer->addChild(leftMark);
            }
            if (rightMark) {
                rightMark->setScale(.58f);
                rightMark->setPosition({315.f, 112.f});
                m_mainLayer->addChild(rightMark);
            }

            auto message = CCLabelBMFont::create(
                "This mod could not be tested on Android or macOS because we don't have access to those devices. If you encounter any bugs, please report them on the GitHub Issues page.",
                "bigFont.fnt");
            if (message) {
                message->setScale(.38f);
                message->setWidth(245.f);
                message->setAlignment(kCCTextAlignmentCenter);
                message->setPosition({180.f, 111.f});
                m_mainLayer->addChild(message);
            }

            auto menu = CCMenu::create();
            menu->setPosition({180.f, 38.f});
            menu->setLayout(RowLayout::create()->setGap(12.f));

            auto dismiss = CCMenuItemExt::createSpriteExtra(
                ButtonSprite::create("Dismiss", "goldFont.fnt", "GJ_button_01.png", .62f),
                [this](auto) { this->onClose(nullptr); });
            auto issues = CCMenuItemExt::createSpriteExtra(
                ButtonSprite::create("Open Issues", "goldFont.fnt", "GJ_button_01.png", .62f),
                [this](auto) {
                    utils::web::openLinkInBrowser("https://github.com/0ccularPixel/Even-More-Indexes/issues");
                    this->onClose(nullptr);
                });
            menu->addChild(dismiss);
            menu->addChild(issues);
            menu->updateLayout();
            m_mainLayer->addChild(menu);
            return true;
        }
    public:
        static UnsupportedPlatformPopup* create() {
            auto ret = new UnsupportedPlatformPopup();
            if (ret && ret->init()) {
                ret->autorelease();
                return ret;
            }
            delete ret;
            return nullptr;
        }
    };

    static void showUnsupportedPlatformNotice() {
        if (Mod::get()->getSavedValue<bool>("unsupported-platform-notice-shown", false)) return;
        if (auto popup = UnsupportedPlatformPopup::create()) {
            Mod::get()->setSavedValue("unsupported-platform-notice-shown", true);
            popup->show();
        }
    }

    static void previewDiscordPrompt();

    class IndexToolsPopup : public Popup {
        CCNode* m_content = nullptr;
        CCNode* m_tabs = nullptr;
        std::function<void()> m_onChange;
        int m_tab = 0;
        void buildTab() {
            if (m_content) m_mainLayer->removeChild(m_content, true);
            m_content = CCNode::create();
            m_content->setID("emi-tools-content");
            m_mainLayer->addChild(m_content);
            auto heading = CCLabelBMFont::create(
                m_tab == 0 ? "SHARE & BACKUP" : m_tab == 1 ? "INDEX ORDER" :
                m_tab == 2 ? "HEALTH & DIAGNOSTICS" : "DEVELOPER TOOLS", "goldFont.fnt");
            heading->setScale(.48f); heading->setPosition({195.f, 195.f}); m_content->addChild(heading);
            auto subtitle = CCLabelBMFont::create(
                m_tab == 0 ? "Move index data in and out, or open its API." :
                m_tab == 1 ? "Reorder, pin and organize your index sources." :
                m_tab == 2 ? "Inspect source health and export diagnostics." :
                "Advanced connection and diagnostic shortcuts.", "bigFont.fnt");
            subtitle->setScale(.31f); subtitle->setOpacity(190); subtitle->setPosition({195.f, 178.f}); m_content->addChild(subtitle);
            auto actions = CCMenu::create(); actions->setPosition({0.f, 0.f}); m_content->addChild(actions);
            auto addAction = [&](char const* label, char const* frame, float x, float y, std::function<void()> callback) {
                auto bg = NineSlice::create("GJ_button_01.png");
                if (!bg) return;
                bg->setContentSize({148.f, 42.f});
                auto item = CCMenuItemExt::createSpriteExtra(bg, [callback = std::move(callback), this](auto) {
                    callback(); if (m_onChange) m_onChange();
                });
                item->setContentSize({148.f, 42.f});
                if (frame) {
                    auto icon = CCSprite::createWithSpriteFrameName(frame);
                    if (!icon && std::string(frame) == "particle_355_001.png")
                        icon = CCSprite::createWithSpriteFrameName("particle_35_001.png");
                    if (icon) {
                        float iconScale = .42f;
                        if (std::string(frame) == "particle_355_001.png") iconScale = 1.365f;
                        else if (std::string(frame) == "GJ_importBtn_001.png" ||
                                 std::string(frame) == "GJ_exportBtn_001.png") iconScale = 1.145f;
                        else if (std::string(frame) == "GJ_viewLevelsBtn_001.png") iconScale = .67f;
                        else if (std::string(frame) == "GJ_deleteIcon_001.png" && std::string(label) == "Remove Offline") iconScale = .945f;
                        icon->setScale(iconScale);
                        icon->setPosition({20.f, 21.f});
                        bg->addChild(icon, 2);
                    }
                }
                auto text = CCLabelBMFont::create(label, "bigFont.fnt");
                text->setScale(.34f); text->setAnchorPoint({0.f, .5f}); text->setPosition({39.f, 21.f}); bg->addChild(text, 2);
                item->setPosition({x, y}); actions->addChild(item);
            };
            if (m_tab == 0) {
                addAction("Copy Index Info", "GJ_shareBtn_001.png", 112.f, 145.f, [] { copySelectedSource(); });
                addAction("Import Backup", "GJ_importBtn_001.png", 278.f, 145.f, [] { importBackupFromFile(); });
                addAction("Export Backup", "GJ_exportBtn_001.png", 112.f, 94.f, [] { exportBackupToFile(); });
                addAction("Open API", "GJ_viewLevelsBtn_001.png", 278.f, 94.f, [] { openActiveAPI(); });
                addAction("Copy API URL", "GJ_shareBtn_001.png", 112.f, 43.f, [] { copyActiveURL(); });
            } else if (m_tab == 1) {
                addAction("Sort A-Z", "GJ_sortIcon_001.png", 112.f, 145.f, [] { sortSourcesAlphabetically(); });
                addAction("Sort by Health", "GJ_updateBtn_001.png", 278.f, 145.f, [] { sortSourcesByHealth(); });
                addAction("Pin Selected", "geode.loader/pin.png", 112.f, 94.f, [] { pinSelectedSource(true); });
                addAction("Unpin Selected", "geode.loader/pin.png", 278.f, 94.f, [] { pinSelectedSource(false); });
                addAction("Move to Top", "GJ_sortIcon_001.png", 112.f, 43.f, [] { moveSelectedToGroupTop(); });
                addAction("Clear Pins", "GJ_deleteIcon_001.png", 278.f, 43.f, [] { unpinAllSources(); });
            } else if (m_tab == 2) {
                addAction("Export Report", "GJ_shareBtn_001.png", 112.f, 145.f, [] { exportDiagnosticsToFile(); });
                addAction("Health Details", "particle_355_001.png", 278.f, 145.f, [] { showSelectedHealth(); });
                addAction("Remove Offline", "GJ_deleteIcon_001.png", 112.f, 94.f, [] { removeUnavailableSources(); });
                addAction("Copy Report", "GJ_shareBtn_001.png", 278.f, 94.f, [] { copyDiagnosticsReport(); });
            } else {
                addAction("Connections", "GJ_infoIcon_001.png", 112.f, 145.f, [] { copyDiagnosticsReport(); });
                addAction("Active Health", "particle_355_001.png", 278.f, 145.f, [] { showSelectedHealth(); });
                addAction("Open Active API", "GJ_viewLevelsBtn_001.png", 112.f, 94.f, [] { openActiveAPI(); });
                addAction("Export Report", "GJ_shareBtn_001.png", 278.f, 94.f, [] { exportDiagnosticsToFile(); });
                addAction("Platform Notice", "exMark_001.png", 112.f, 43.f, [] {
                    if (auto popup = UnsupportedPlatformPopup::create()) popup->show();
                });
                addAction("Discord Popup", "GJ_shareBtn_001.png", 278.f, 43.f, [] {
                    previewDiscordPrompt();
                });
            }
        }
        void buildTabs() {
            if (m_tabs) m_mainLayer->removeChild(m_tabs, true);
            auto tabs = CCMenu::create();
            tabs->setPosition({0.f, 0.f});
            m_tabs = tabs;
            auto addTab = [&](char const* label, char const* frame, int index, float x) {
                auto bg = NineSlice::create("GJ_button_01.png");
                if (!bg) return;
                bg->setContentSize({88.f, 38.f});
                bool active = m_tab == index;
                bg->setOpacity(active ? 255 : 180);
                if (active) bg->setColor({120, 175, 235});
                auto item = CCMenuItemExt::createSpriteExtra(bg, [this, index](auto) {
                    if (m_tab == index) return;
                    m_tab = index;
                    buildTabs();
                    buildTab();
                });
                item->setContentSize({88.f, 38.f});
                auto icon = CCSprite::createWithSpriteFrameName(frame);
                if (!icon && std::string(frame) == "particle_355_001.png")
                    icon = CCSprite::createWithSpriteFrameName("particle_35_001.png");
                if (icon) {
                    icon->setScale(std::string(frame) == "particle_355_001.png" ? 1.365f :
                                   std::string(frame) == "GJ_sortIcon_001.png" ? .84f : .34f);
                    icon->setPosition({17.f, 19.f});
                    bg->addChild(icon, 2);
                }
                auto text = CCLabelBMFont::create(label, "bigFont.fnt");
                text->setScale(.31f); text->setAnchorPoint({0.f, .5f}); text->setPosition({31.f, 19.f}); bg->addChild(text, 2);
                item->setPosition({x, 238.f}); tabs->addChild(item);
            };
            addTab("Share", "GJ_shareBtn_001.png", 0, 60.f);
            addTab("Order", "GJ_sortIcon_001.png", 1, 150.f);
            addTab("Health", "particle_355_001.png", 2, 240.f);
            if (Mod::get()->getSettingValue<bool>("developer-mode")) addTab("Dev", "GJ_optionsBtn_001.png", 3, 330.f);
            m_mainLayer->addChild(tabs);
        }
        bool init(std::function<void()> onChange) {
            m_onChange = std::move(onChange);
            if (!Popup::init(390.f, 300.f)) return false;
            setTitle("Index Tools");
            buildTabs();
            buildTab();
            return true;
        }
    public:
        static IndexToolsPopup* create(std::function<void()> onChange = {}) {
            auto ret = new IndexToolsPopup();
            if (ret && ret->init(std::move(onChange))) { ret->autorelease(); return ret; }
            delete ret; return nullptr;
        }
    };

    class IndexChoicePopup : public Popup {
        std::vector<std::pair<std::string,int>> m_choices;
        bool m_multi=false;
        int m_selected=0;
        std::function<void(int)> m_onSelect;
        std::vector<CCMenuItemToggler*> m_toggles;
        std::vector<NineSlice*> m_rowBackgrounds;
        bool init(std::string title,std::vector<std::pair<std::string,int>> choices,int selected,bool multi,std::function<void(int)> onSelect) {
            m_choices=std::move(choices); m_selected=selected; m_multi=multi; m_onSelect=std::move(onSelect);
            if(!Popup::init(420.f,260.f)) return false;
            setTitle(title);
            auto scrollBackground=NineSlice::create("geode.loader/black-square.png");
            if(scrollBackground) {
                scrollBackground->setContentSize({380.f,150.f});
                scrollBackground->setPosition({210.f,130.f});
                scrollBackground->setColor({92,64,43});
                scrollBackground->setOpacity(245);
                scrollBackground->setID("emi-tag-scroll-background");
                m_mainLayer->addChild(scrollBackground,1);
            }
            auto scroll=ScrollLayer::create(CCSize{380.f,150.f},true,true);
            scroll->setID("emi-tag-scroll-frame");
            scroll->setPosition({210.f,130.f});
            auto stencil=NineSlice::create("geode.loader/black-square.png");
            if(stencil) { stencil->setContentSize({380.f,150.f}); scroll->setStencil(stencil); }
            scroll->m_contentLayer->setContentWidth(380.f);
            scroll->m_contentLayer->setAnchorPoint({0.f,0.f});
            scroll->m_contentLayer->setLayout(ScrollLayer::createDefaultListLayout(4.f));
            scroll->m_contentLayer->setID("emi-tag-scroll-content");
            m_toggles.clear();
            m_rowBackgrounds.clear();
            for(auto const& choice:m_choices) {
                int value=choice.second;
                bool active=m_multi?activeIndexTags.count(value)!=0:value==m_selected;
                auto row=CCNode::create(); row->setContentSize({380.f,31.f});
                auto bg=NineSlice::create("GJ_button_01-uhd.png"); if(!bg) continue;
                bg->setContentSize({372.f,29.f});
                bg->setPosition({190.f,15.5f});
                bg->setOpacity(255);
                bg->setColor(active?ccColor3B{125,190,255}:ccColor3B{255,255,255});
                row->addChild(bg);
                char const* frame=nullptr;
                if(value==1) frame="geode.loader/pin.png";
                else if(value==2) frame="geode.loader/globe.png";
                else if(value==3) frame="GJ_updateBtn_001.png";
                else if(value==4) frame="GJ_closeBtn_001.png";
                else if(value==5) frame="GJ_infoIcon_001.png";
                else if(value==6) frame="GJ_starBtn_001.png";
                else if(value==7) frame="GJ_checkOff_001.png";
                else if(!m_multi && value==0) frame="GJ_sortIcon_001.png";
                if(frame) {
                    auto icon=CCSprite::createWithSpriteFrameName(frame);
                    if(icon) { icon->setScale(.38f); icon->setPosition({27.f,14.5f}); bg->addChild(icon,2); }
                }
                auto label=CCLabelBMFont::create(choice.first.c_str(),"bigFont.fnt");
                label->setScale(.38f); label->setAnchorPoint({0.f,.5f});
                label->setPosition({frame?55.f:36.f,14.5f}); bg->addChild(label,2);
                auto toggleMenu=CCMenu::create();
                toggleMenu->setPosition({0.f,0.f});
                auto toggle=CCMenuItemExt::createTogglerWithStandardSprites(.55f,
                    [this,value,bg](CCMenuItemToggler* sender) {
                        bool now=sender->isToggled();
                        if(m_multi) {
                            if(now) activeIndexTags.insert(value);
                            else activeIndexTags.erase(value);
                            bg->setColor(now?ccColor3B{125,190,255}:ccColor3B{255,255,255});
                            if(m_onSelect) m_onSelect(value);
                        } else if(!now) {
                            // Sort is single-select: tapping the active option
                            // must not leave the menu with no selected ordering.
                            sender->toggle(true);
                            return;
                        } else if(now) {
                            m_selected=value;
                            for(size_t i=0;i<m_toggles.size();++i) {
                                auto other=m_toggles[i];
                                if(other && other!=sender) other->toggle(false);
                                if(i<m_rowBackgrounds.size() && m_rowBackgrounds[i])
                                    m_rowBackgrounds[i]->setColor(m_choices[i].second==value?ccColor3B{125,190,255}:ccColor3B{255,255,255});
                            }
                            if(m_onSelect) m_onSelect(value);
                        }
                    });
                toggle->setID(fmt::format("emi-choice-toggle-{}",value));
                toggle->toggle(active);
                toggle->setPosition({350.f,15.5f});
                toggleMenu->addChild(toggle);
                row->addChild(toggleMenu);
                m_toggles.push_back(toggle);
                m_rowBackgrounds.push_back(bg);
                scroll->m_contentLayer->addChild(row);
            }
            scroll->m_contentLayer->updateLayout();
            scroll->scrollToTop();
            m_mainLayer->addChild(scroll,2);
            if(m_multi) {
                auto clearBG=NineSlice::create("GJ_button_01-uhd.png");
                if(clearBG) {
                    clearBG->setContentSize({112.f,28.f});
                    auto clearItem=CCMenuItemExt::createSpriteExtra(clearBG,[this](auto) {
                        activeIndexTags.clear();
                        if(m_onSelect) m_onSelect(0);
                        this->removeFromParent();
                    });
                    auto deleteIcon=CCSprite::createWithSpriteFrameName("GJ_deleteIcon_001.png");
                    if(deleteIcon) { deleteIcon->setScale(.42f); deleteIcon->setPosition({18.f,14.f}); clearBG->addChild(deleteIcon,2); }
                    auto clearLabel=CCLabelBMFont::create("Clear","bigFont.fnt");
                    clearLabel->setScale(.38f); clearLabel->setAnchorPoint({0.f,.5f});
                    clearLabel->setPosition({34.f,14.f}); clearBG->addChild(clearLabel,2);
                    clearItem->setPosition({210.f,22.f});
                    auto clearMenu=CCMenu::create(); clearMenu->setPosition({0.f,0.f});
                    clearMenu->addChild(clearItem); m_mainLayer->addChild(clearMenu);
                }
            }
            return true;
        }
    public:
        static IndexChoicePopup* create(std::string title,std::vector<std::pair<std::string,int>> choices,int selected,bool multi,std::function<void(int)> onSelect) {
            auto ret=new IndexChoicePopup();
            if(ret&&ret->init(std::move(title),std::move(choices),selected,multi,std::move(onSelect))) { ret->autorelease(); return ret; }
            delete ret; return nullptr;
        }
    };

    class IndexManagerPopup : public Popup {
        ScrollLayer* m_list = nullptr;
        NineSlice* m_listBackground = nullptr;
        CCMenu* m_footer = nullptr;
        TextInput* m_searchInput = nullptr;
        CCNode* m_filterControls = nullptr;

        void buildSearchControls() {
            if(m_searchInput) return;
            m_searchInput=TextInput::create(250.f,"Search indexes");
            if(m_searchInput) {
                m_searchInput->setID("emi-index-search"); m_searchInput->setPosition({145.f,224.f});
                m_searchInput->setFontScale(.48f); m_searchInput->setPlaceholderScale(.48f);
                m_searchInput->setCallback([this](std::string const& value){ indexSearchText=value; rebuildList(false); });
                m_mainLayer->addChild(m_searchInput,5);
            }
            buildSearchControlsRefreshState();
        }
        void buildSearchControlsRefreshState() {
            if(m_filterControls) m_mainLayer->removeChild(m_filterControls,true);
            m_filterControls=CCNode::create(); m_filterControls->setID("emi-index-filter-controls");
            m_mainLayer->addChild(m_filterControls,5);
            auto menu=CCMenu::create(); menu->setPosition({0.f,0.f}); m_filterControls->addChild(menu);
            auto add=[&](char const* id,char const* frame,float x,bool active,std::function<void()> cb) {
                auto bg=NineSlice::create("GJ_button_01-uhd.png"); if(!bg) return;
                bg->setContentSize({28.f,25.f}); bg->setOpacity(active?255:205);
                auto item=CCMenuItemExt::createSpriteExtra(bg,[cb=std::move(cb)](auto){cb();});
                item->setID(id);
                auto icon=CCSprite::createWithSpriteFrameName(frame);
                if(icon){icon->setScale(.48f);icon->setPosition({14.f,12.5f});item->addChild(icon,2);}
                item->setPosition({x,224.f});menu->addChild(item);
            };
            add("emi-index-clear-filter","GJ_deleteIcon_001.png",292.f,!activeIndexTags.empty()||indexSortMode!=0||!indexSearchText.empty(),[this]{
                indexSearchText.clear();activeIndexTags.clear();indexSortMode=0;
                if(m_searchInput)m_searchInput->setString("");
                rebuildList(false);buildSearchControlsRefreshState();
            });
            add("emi-index-sort","GJ_sortIcon_001.png",326.f,indexSortMode!=0,[this]{
                auto p=IndexChoicePopup::create("Sort Indexes",{{"Default",0},{"A-Z",1},{"Recently Listed",2},{"Z-A",3}},indexSortMode,false,[this](int mode){
                    indexSortMode=mode;rebuildList(false);buildSearchControlsRefreshState();
                });if(p)p->show();
            });
            add("emi-index-filters","GJ_filterIcon_001.png",360.f,!activeIndexTags.empty(),[this]{
                auto p=IndexChoicePopup::create("Filter Indexes",{{"Pinned",1},{"Online",2},{"Semi-online",3},{"Offline",4},{"Invalid",5},{"Verified",6},{"Unverified",7}},0,true,[this](int){
                    rebuildList(false);buildSearchControlsRefreshState();
                });if(p)p->show();
            });
        }

        void refresh() {
            save();
            rebuildList(true);
        }

        void rebuildList(bool forceHealthChecks = false) {
            if (m_list) {
                m_mainLayer->removeChild(m_list, true);
                m_list = nullptr;
            }
            if (m_listBackground) {
                m_mainLayer->removeChild(m_listBackground, true);
                m_listBackground = nullptr;
            }
        // ScrollLayer's CCRect overload treats the rectangle as the frame's
        // geometry, while the size overload creates a clean local clipping frame.
        // Position that frame explicitly in the popup's coordinate space.
        // Use Geode's own rounded black-square resource as a NineSlice.
        // It must sit above Popup's full-size background to remain visible.
        auto listBackground = NineSlice::create("geode.loader/black-square.png");
        if (listBackground) {
            listBackground->setContentSize({380.f, 150.f});
            listBackground->setPosition({210.f, 130.f});
            listBackground->setColor({92, 64, 43});
            listBackground->setOpacity(245);
            listBackground->setID("emi-index-scroll-background");
            m_mainLayer->addChild(listBackground, 1);
            m_listBackground = listBackground;
        }
        auto list = ScrollLayer::create(CCSize{380.f, 150.f}, true, true);
        list->setPosition({210.f, 130.f});
        list->setID("emi-index-scroll-frame");
        auto listStencil = NineSlice::create("geode.loader/black-square.png");
        if (listStencil) {
            listStencil->setContentSize({380.f, 150.f});
            list->setStencil(listStencil);
        }
        list->m_contentLayer->setPosition({0.f, 78.f});
        list->m_contentLayer->setContentWidth(380.f);
        list->m_contentLayer->setAnchorPoint({0.f, 0.f});
        list->m_contentLayer->setID("emi-index-scroll-content");
        list->m_contentLayer->setLayout(ScrollLayer::createDefaultListLayout(7.f));

        std::vector<size_t> visibleSources;
        auto lowerSearch = indexSearchText;
        std::transform(lowerSearch.begin(), lowerSearch.end(), lowerSearch.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        for (size_t sourceIndex = 0; sourceIndex < sources.size(); ++sourceIndex) {
            auto const& source = sources[sourceIndex];
            auto searchable = source.name + " " + source.apiURL;
            std::transform(searchable.begin(), searchable.end(), searchable.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (!lowerSearch.empty() && searchable.find(lowerSearch) == std::string::npos) continue;
            if(activeIndexTags.count(1)&&!source.pinned) continue;
            auto report=healthReports.find(source.apiURL);
            auto state=report==healthReports.end()?std::string("Unchecked"):report->second.state;
            if(activeIndexTags.count(2)&&state!="Online") continue;
            if(activeIndexTags.count(3)&&state!="Partial") continue;
            if(activeIndexTags.count(4)&&state!="Offline") continue;
            if(activeIndexTags.count(5)&&state!="Invalid") continue;
            if(activeIndexTags.count(6)&&source.apiURL!="https://api.geode-sdk.org"&&source.apiURL!="https://open-geode.ir") continue;
            if(activeIndexTags.count(7)&&(source.apiURL=="https://api.geode-sdk.org"||source.apiURL=="https://open-geode.ir")) continue;
            visibleSources.push_back(sourceIndex);
        }
        if (indexSortMode != 0) {
            std::stable_sort(visibleSources.begin(), visibleSources.end(), [](size_t left, size_t right) {
                auto const& a = sources[left];
                auto const& b = sources[right];
                if (a.pinned != b.pinned) return a.pinned;
                if (indexSortMode == 2) return left > right;
                auto lower = [](std::string value) {
                    std::transform(value.begin(), value.end(), value.begin(),
                        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    return value;
                };
                auto an = lower(a.name), bn = lower(b.name);
                return indexSortMode == 3 ? an > bn : an < bn;
            });
        }
        for (size_t visibleIndex = 0; visibleIndex < visibleSources.size(); ++visibleIndex) {
            size_t i = visibleSources[visibleIndex];
            auto row = CCNode::create();
            // Keep the row's origin aligned with the viewport. The default
            // list layout positions full-width rows consistently; offsetting a
            // narrower row here also shifts the right-side controls.
            row->setAnchorPoint({0.f, 0.f});
            row->setContentSize({380.f, 26.f});
            row->setID(fmt::format("emi-index-row-{}", i));

            // Keep labels on a plain node and interactive items in their own menu.
            // CCMenu recalculates its content bounds from menu items, which caused
            // the row's text to be positioned outside the visible scroll viewport.
            auto controls = CCMenu::create();
            controls->setAnchorPoint({0.f, 0.f});
            controls->setPosition({0.f, 0.f});
            controls->setContentSize({380.f, 26.f});
            controls->setID(fmt::format("emi-index-row-controls-{}", i));
            row->addChild(controls);

            auto check = CCMenuItemExt::createTogglerWithStandardSprites(.55f,
                [this, i](CCMenuItemToggler*) {
                selected = static_cast<int>(i);
                save();
                refresh();
                });
            check->toggle(static_cast<int>(i) == selected);
            check->setPosition({253.f, 13.f});
            controls->addChild(check);

            auto displayName = sources[i].name;
            if (displayName.size() > 22) displayName = displayName.substr(0, 19) + "...";
            if (static_cast<int>(i) == selected) displayName = "> " + displayName;
            auto label = CCLabelBMFont::create(displayName.c_str(), "bigFont.fnt");
            label->setID(fmt::format("emi-index-name-{}", i));
            label->setScale(.38f);
            label->setAnchorPoint({0.f, .5f});
            label->setPosition({36.f, 13.f});
            if (static_cast<int>(i) == selected) label->setColor({160, 220, 255});
            row->addChild(label);

            auto statusLabel = CCLabelBMFont::create("Checking", "bigFont.fnt");
            statusLabel->setID(fmt::format("emi-index-status-{}", i));
            statusLabel->setScale(.30f);
            statusLabel->setAnchorPoint({0.f, .5f});
            statusLabel->setPosition({163.f, 13.f});
            statusLabel->setVisible(Mod::get()->getSettingValue<bool>("show-status-labels"));
            statusLabel->setColor({235, 175, 65});
            row->addChild(statusLabel);

            auto durationLabel = CCLabelBMFont::create("— ms", "chatFont.fnt");
            durationLabel->setID(fmt::format("emi-index-duration-{}", i));
            durationLabel->setScale(.27f);
            durationLabel->setAnchorPoint({0.f, .5f});
            durationLabel->setPosition({164.f, 3.f});
            durationLabel->setOpacity(255);
            durationLabel->setVisible(Mod::get()->getSettingValue<bool>("show-connection-times"));
            row->addChild(durationLabel);

            auto statusOuter = CCDrawNode::create();
            statusOuter->drawDot({0.f, 0.f}, 4.f, ccc4f(0.f, 0.f, 0.f, 1.f));
            statusOuter->setPosition({215.f, 13.f});
            row->addChild(statusOuter);
            auto statusInner = CCDrawNode::create();
            statusInner->drawDot({0.f, 0.f}, 2.4f, ccc4f(0.92f, 0.62f, 0.18f, 1.f));
            statusInner->setPosition({215.f, 13.f});
            row->addChild(statusInner);

            auto statusURL = sources[i].apiURL + "/v1/mods?limit=1&emi-internal-check=1";
            auto checkedURL = sources[i].apiURL;
            auto requestStarted = std::chrono::steady_clock::now();
            Ref<CCLabelBMFont> statusLabelRef = statusLabel;
            Ref<CCLabelBMFont> durationLabelRef = durationLabel;
            Ref<CCDrawNode> statusInnerRef = statusInner;
            auto existingHealth = healthReports.find(checkedURL);
            bool shouldCheck = Mod::get()->getSettingValue<bool>("check-index-health") &&
                (forceHealthChecks || existingHealth == healthReports.end());
            if (shouldCheck && (forceHealthChecks || healthChecksInFlight.insert(checkedURL).second)) async::spawn(
                web::WebRequest().timeout(asp::Duration::fromSecs(
                    Mod::get()->getSettingValue<int>("health-check-timeout")
                )).get(statusURL),
                [statusLabelRef, durationLabelRef, statusInnerRef, checkedURL, requestStarted](web::WebResponse response) {
                    healthChecksInFlight.erase(checkedURL);
                    if (!statusLabelRef || !durationLabelRef || !statusInnerRef) return;
                    auto statusLabel = statusLabelRef;
                    auto statusInner = statusInnerRef;
                    statusInner->clear();
                    ccColor4B unused = {0, 0, 0, 0};
                    ccColor4F dotColor = ccc4f(0.9f, 0.18f, 0.18f, 1.f);
                    ccColor3B textColor = {225, 75, 75};
                    std::string state = "Offline";
                    if (response.code() == 0) {
                        // No HTTP response: DNS, TLS, timeout, or connection failure.
                    } else if (response.code() >= 500) {
                        state = "Partial";
                        dotColor = ccc4f(0.95f, 0.58f, 0.12f, 1.f);
                        textColor = {245, 170, 65};
                    } else if (!response.ok()) {
                        state = "Invalid";
                        dotColor = ccc4f(0.48f, 0.48f, 0.48f, 1.f);
                        textColor = {155, 155, 155};
                    } else {
                        auto parsed = matjson::parse(response.string().unwrapOr(""));
                        if (parsed.isOk()) {
                            auto const& root = parsed.unwrap();

                            // Geode-compatible indexes do not all serialize the
                            // success error field identically: some return "",
                            // while others (including the PHP-backed OGI API)
                            // return null. Both represent a successful response.
                            bool successfulResponse = root.isObject() &&
                                (!root.contains("error") || root["error"].isNull() ||
                                    (root["error"].isString() &&
                                     root["error"].asString().unwrapOr("").empty()));

                            auto countRegisteredMods = [](auto const& mods) {
                                size_t count = 0;
                                if (auto modArray = mods.asArray(); modArray.isOk()) {
                                    for (auto const& mod : modArray.unwrap()) {
                                        if (mod.isObject() && mod.contains("id") &&
                                            mod["id"].isString() &&
                                            !mod["id"].asString().unwrapOr("").empty()) {
                                            ++count;
                                        }
                                    }
                                }
                                return count;
                            };

                            bool hasModsArray = false;
                            size_t registeredMods = 0;
                            if (root.contains("payload") && root["payload"].isObject() &&
                                root["payload"].contains("data") && root["payload"]["data"].isArray()) {
                                hasModsArray = true;
                                registeredMods = countRegisteredMods(root["payload"]["data"]);
                            } else if (root.contains("data") && root["data"].isArray()) {
                                // Also accept compatible indexes which expose
                                // the mod collection directly at the root.
                                hasModsArray = true;
                                registeredMods = countRegisteredMods(root["data"]);
                            }

                            if (successfulResponse && hasModsArray) {
                                if (registeredMods > 0) {
                                    state = "Online";
                                    dotColor = ccc4f(0.16f, 0.82f, 0.34f, 1.f);
                                    textColor = {65, 220, 105};
                                } else {
                                    // The API is reachable and compatible, but
                                    // it currently has no registered mods.
                                    state = "Partial";
                                    dotColor = ccc4f(0.95f, 0.58f, 0.12f, 1.f);
                                    textColor = {245, 170, 65};
                                }
                            } else if (root.isObject() && root.contains("error") &&
                                root["error"].isString() &&
                                !root["error"].asString().unwrapOr("").empty()) {
                                state = "Partial";
                                dotColor = ccc4f(0.95f, 0.58f, 0.12f, 1.f);
                                textColor = {245, 170, 65};
                            } else {
                                state = "Invalid";
                                dotColor = ccc4f(0.48f, 0.48f, 0.48f, 1.f);
                                textColor = {155, 155, 155};
                            }
                        } else {
                            state = "Invalid";
                            dotColor = ccc4f(0.48f, 0.48f, 0.48f, 1.f);
                            textColor = {155, 155, 155};
                        }
                    }
                    statusLabel->setString(state.c_str());
                    statusLabel->setPositionX(171.f);
                    statusLabel->setColor(textColor);
                    statusInner->drawDot({0.f, 0.f}, 2.4f, dotColor);
                    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - requestStarted
                    ).count();
                    healthReports[checkedURL] = {
                        state, response.code(), elapsed, std::string(response.errorMessage())
                    };
                    durationLabelRef->setString(fmt::format("{} ms", elapsed).c_str());
                }
            );
            else if (!Mod::get()->getSettingValue<bool>("check-index-health")) {
                healthReports[checkedURL] = {
                    "Paused", 0, 0, "Health checks are disabled in EMI settings."
                };
                statusLabel->setString("Paused");
                statusLabel->setPositionX(171.f);
                durationLabel->setString("— ms");
                statusLabel->setColor({155, 155, 155});
                statusInner->clear();
                statusInner->drawDot({0.f, 0.f}, 2.4f, ccc4f(0.48f, 0.48f, 0.48f, 1.f));
            } else if (existingHealth != healthReports.end()) {
                auto const& cached = existingHealth->second;
                ccColor4F dot = ccc4f(.48f, .48f, .48f, 1.f);
                ccColor3B color = {155, 155, 155};
                if (cached.state == "Online") { dot = ccc4f(.16f, .82f, .34f, 1.f); color = {65, 220, 105}; }
                else if (cached.state == "Partial") { dot = ccc4f(.95f, .58f, .12f, 1.f); color = {245, 170, 65}; }
                else if (cached.state == "Offline") { dot = ccc4f(.9f, .18f, .18f, 1.f); color = {225, 75, 75}; }
                statusLabel->setString(cached.state.c_str());
                statusLabel->setPositionX(171.f);
                durationLabel->setString(fmt::format("{} ms", cached.durationMs).c_str());
                statusLabel->setColor(color);
                statusInner->clear();
                statusInner->drawDot({0.f, 0.f}, 2.4f, dot);
            }

            auto pinIcon = CCSprite::createWithSpriteFrameName("geode.loader/pin.png");
            if (pinIcon) {
                pinIcon->setColor(sources[i].pinned ? ccYELLOW : ccWHITE);
                pinIcon->setOpacity(sources[i].pinned ? 255 : 175);
            }
            auto pin = CCMenuItemExt::createSpriteExtra(
                pinIcon,
                [this, i](auto) {
                auto sourceIndex = static_cast<int>(i);
                if (sourceIndex < 0 || sourceIndex >= static_cast<int>(sources.size())) return;
                auto source = sources[sourceIndex];
                auto selectedURL = selected >= 0 && selected < static_cast<int>(sources.size())
                    ? sources[selected].apiURL : std::string{};
                if (!source.pinned) {
                    source.unpinnedPosition = sourceIndex;
                    source.pinned = true;
                    sources.erase(sources.begin() + sourceIndex);
                    auto insertAt = std::find_if(sources.begin(), sources.end(),
                        [](IndexSource const& item) { return !item.pinned; });
                    sources.insert(insertAt, source);
                } else {
                    source.pinned = false;
                    sources.erase(sources.begin() + sourceIndex);
                    auto insertAt = std::min(
                        std::max(source.unpinnedPosition, 0),
                        static_cast<int>(sources.size())
                    );
                    auto firstUnpinned = std::find_if(sources.begin(), sources.end(),
                        [](IndexSource const& item) { return !item.pinned; });
                    auto pinnedCount = static_cast<int>(std::distance(sources.begin(), firstUnpinned));
                    insertAt = std::max(insertAt, pinnedCount);
                    sources.insert(sources.begin() + insertAt, source);
                }
                // Preserve the active source even when pinning moves rows.
                auto selectedIt = std::find_if(sources.begin(), sources.end(),
                    [&](IndexSource const& item) { return item.apiURL == selectedURL; });
                selected = selectedIt == sources.end()
                    ? 0 : static_cast<int>(std::distance(sources.begin(), selectedIt));
                save();
                refresh();
                });
            pin->setID(fmt::format("emi-index-pin-{}", i));
            pin->setScale(.5f);
            pin->setPosition({231.f, 13.f});
            controls->addChild(pin);

            bool canMoveUp = i > 0 && sources[i].pinned == sources[i - 1].pinned;
            auto upIcon = CCSprite::createWithSpriteFrameName("GJ_arrow_02_001.png");
            if (upIcon) {
                upIcon->setRotation(90.f);
                if (!canMoveUp) {
                upIcon->setColor({105, 105, 105});
                upIcon->setOpacity(90);
                }
            }
            auto up = CCMenuItemExt::createSpriteExtra(
                upIcon,
                [this, i](auto) {
                if (i == 0 || i >= sources.size() || sources[i].pinned != sources[i - 1].pinned) return;
                std::swap(sources[i], sources[i - 1]);
                if (selected == static_cast<int>(i)) --selected;
                else if (selected == static_cast<int>(i - 1)) ++selected;
                save();
                refresh();
                });
            up->setID(fmt::format("emi-index-up-{}", i));
            up->setScale(.4f);
            up->setEnabled(canMoveUp);
            up->setPosition({282.f, 13.f});
            controls->addChild(up);

            bool canMoveDown = i + 1 < sources.size() && sources[i].pinned == sources[i + 1].pinned;
            auto downIcon = CCSprite::createWithSpriteFrameName("GJ_arrow_02_001.png");
            if (downIcon) {
                downIcon->setRotation(-90.f);
                if (!canMoveDown) {
                downIcon->setColor({105, 105, 105});
                downIcon->setOpacity(90);
                }
            }
            auto down = CCMenuItemExt::createSpriteExtra(
                downIcon,
                [this, i](auto) {
                if (i + 1 >= sources.size() || i >= sources.size() || sources[i].pinned != sources[i + 1].pinned) return;
                std::swap(sources[i], sources[i + 1]);
                if (selected == static_cast<int>(i)) ++selected;
                else if (selected == static_cast<int>(i + 1)) --selected;
                save();
                refresh();
                });
            down->setID(fmt::format("emi-index-down-{}", i));
            down->setScale(.4f);
            down->setEnabled(canMoveDown);
            down->setPosition({307.f, 13.f});
            controls->addChild(down);

            // Use the original game-atlas frame lookup (not a mod-resource "_spr" lookup).
            CCNode* editIcon = CCSprite::createWithSpriteFrameName("GJ_viewLevelsBtn_001.png");
            auto edit = CCMenuItemExt::createSpriteExtra(editIcon, [this, i](auto) {
                if (i >= sources.size()) return;
                auto editor = SourceEditorPopup::create(static_cast<int>(i), [this] {
                    refresh();
                });
                if (editor) editor->show();
            });
            edit->setID(fmt::format("emi-index-edit-{}", i));
            editIcon->setScale(.25f);
            edit->setContentSize({16.f, 16.f});
            editIcon->setPosition({8.f, 8.f});
            edit->setScale(1.6f); // 1.6x visual size and hitbox
            edit->m_scaleMultiplier = 1.28f;
            edit->setPosition({338.f, 13.f});
            controls->addChild(edit);

            // Original UI used the loader atlas frame lookup, not a mod-resource lookup.
            // Vanilla delete button from GJ_GameSheet03-uhd.plist.
            CCNode* deleteIcon = CCSprite::createWithSpriteFrameName("GJ_trashBtn_001.png");
            auto remove = CCMenuItemExt::createSpriteExtra(deleteIcon, [this, i](auto) {
                if (i >= sources.size()) return;
                auto eraseSource = [this, i] {
                    if (i >= sources.size()) return;
                    auto activeURL = selected >= 0 && selected < static_cast<int>(sources.size())
                        ? sources[selected].apiURL : std::string{};
                    sources.erase(sources.begin() + static_cast<int>(i));
                    if (sources.empty()) selected = 0;
                    else {
                        auto active = std::find_if(sources.begin(), sources.end(),
                            [&](IndexSource const& item) { return item.apiURL == activeURL; });
                        selected = active == sources.end()
                            ? std::min(static_cast<int>(i), static_cast<int>(sources.size()) - 1)
                            : static_cast<int>(std::distance(sources.begin(), active));
                    }
                    save();
                    refresh();
                };
                if (Mod::get()->getSettingValue<bool>("confirm-index-delete")) {
                    createQuickPopup(
                        "Delete Index",
                        fmt::format("Are you sure you want to delete {} from your index list?", sources[i].name),
                        "Cancel", "Delete",
                        [eraseSource](FLAlertLayer*, bool confirmed) { if (confirmed) eraseSource(); }
                    );
                } else eraseSource();
            });
            remove->setID(fmt::format("emi-index-delete-{}", i));
            bool officialIndex = sources[i].apiURL == "https://api.geode-sdk.org";
            if (officialIndex) {
                remove->setEnabled(false);
                remove->setOpacity(127);
            }
            deleteIcon->setScale(.48f);
            remove->setContentSize({16.f, 16.f});
            deleteIcon->setPosition({8.f, 8.f});
            remove->m_scaleMultiplier = 1.28f;
            remove->setPosition({365.f, 13.f});
            controls->addChild(remove);

            list->m_contentLayer->addChild(row);
        }

        // Finish the column layout before asking ScrollLayer to calculate
        // its initial offset. scrollToTop() is important here: changing the
        // content height after ScrollLayer::create otherwise leaves its
        // initial clipping offset stale until the first manual scroll.
        list->m_contentLayer->updateLayout();
        // Apply the requested horizontal coordinate after ColumnLayout,
        // since the layout pass overwrites child positions.
        for (auto node : CCArrayExt<CCNode*>(list->m_contentLayer->getChildren())) {
            if (node) node->setPositionX(175.f);
        }
        m_mainLayer->addChild(list, 2);
        list->scrollToTop();
        m_list = list;
        }

        void buildFooter() {
            if (m_footer) { m_mainLayer->removeChild(m_footer, true); m_footer = nullptr; }
            for (auto id : {"emi-index-bottom-left-menu", "emi-index-bottom-right-menu", "emi-index-top-right-menu",
                "emi-index-add-menu", "emi-index-refresh-menu", "emi-index-settings-menu",
                "emi-index-tools-menu", "emi-index-import-menu", "emi-index-export-menu", "emi-index-bulk-menu"}) {
                if (auto node = m_mainLayer->getChildByID(id)) m_mainLayer->removeChild(node, true);
            }

            // Match the reference layout: controls sit directly on the popup's
            // bottom corners, while the standard GD info button sits top-right.
            auto bottomLeft = CCMenu::create();
            bottomLeft->setID("emi-index-bottom-left-menu");
            bottomLeft->setPosition({0.f, 0.f});
            m_mainLayer->addChild(bottomLeft);

            auto bottomRight = CCMenu::create();
            bottomRight->setID("emi-index-bottom-right-menu");
            bottomRight->setPosition({0.f, 0.f});
            m_mainLayer->addChild(bottomRight);

            auto bottomCenter = CCMenu::create();
            bottomCenter->setID("emi-index-bottom-center-menu");
            bottomCenter->setPosition({0.f, 0.f});
            m_mainLayer->addChild(bottomCenter);

            auto addButton = [](CCMenu* menu, char const* id, char const* frame,
                CCPoint position, float iconScale, float hitboxScale, std::function<void()> callback) {
                auto icon = CCSprite::createWithSpriteFrameName(frame);
                auto item = CCMenuItemExt::createSpriteExtra(icon,
                    [callback = std::move(callback)](auto) { callback(); });
                item->setID(id);
                if (icon) {
                    icon->setScale(iconScale);
                    auto size = icon->getContentSize();
                    auto width = std::max(16.f, size.width * iconScale * hitboxScale);
                    auto height = std::max(16.f, size.height * iconScale * hitboxScale);
                    item->setContentSize({width, height});
                    icon->setPosition({width / 2.f, height / 2.f});
                }
                item->setPosition(position);
                menu->addChild(item);
                return item;
            };

            // Bottom-left pair: larger native sprites, aligned to the same baseline.
            auto refreshFrame = CCSpriteFrameCache::sharedSpriteFrameCache()->spriteFrameByName("GJ_updateBtn_001.png")
                ? "GJ_updateBtn_001.png" : "GJ_reloadBtn_001.png";
            addButton(bottomLeft, "emi-index-refresh", refreshFrame,
                {20.f, 12.f}, 1.0f, 1.12f, [this] { this->refresh(); });
            addButton(bottomLeft, "emi-index-settings", "GJ_optionsBtn_001.png",
                {76.f, 12.f}, 1.0f, 1.12f, [] { openSettingsPopup(Mod::get()); });

            // Bottom-right cluster, ordered exactly like the edited reference.
            addButton(bottomRight, "emi-index-tools", "sideBtn_config_001.png",
                {302.f, 12.f}, 1.30625f, 1.15f, [this] {
                    auto popup = IndexToolsPopup::create([this] { this->refresh(); });
                    if (popup) popup->show();
                });
            addButton(bottomRight, "emi-index-import", "GJ_importBtn_001.png",
                {338.f, 12.f}, 1.30625f, 1.15f, [] { importBackupFromFile(); });
            addButton(bottomRight, "emi-index-export", "GJ_exportBtn_001.png",
                {375.f, 12.f}, 1.30625f, 1.15f, [] { exportBackupToFile(); });
            addButton(bottomRight, "emi-index-add", "geode.loader/file-add.png",
                {418.f, 12.f}, 1.54f, 1.12f, [this] {
                    auto editor = SourceEditorPopup::create(-1, [this] { this->refresh(); });
                    if (editor) editor->show();
                });

        }
        bool init() {
            if (!Popup::init(420.f, 280.f)) return false;
            setTitle("Even More Indexes");
            setID("emi-index-manager");

            rebuildList();
            buildSearchControls();
            buildFooter();
            return true;
        }

    public:
        static IndexManagerPopup* create() {
            auto ret = new IndexManagerPopup();
            if (ret && ret->init()) {
                ret->autorelease();
                return ret;
            }
            delete ret;
            return nullptr;
        }
    };

    class DiscordPromptPopup : public Popup {
        bool init() {
            if (!Popup::init(360.f, 190.f)) return false;
            setTitle("Even More Indexes");

            auto message = CCLabelBMFont::create(
                "Enjoying Even More Indexes? Join the Discord server for sneak peeks, more indexes, and a better experience!",
                "bigFont.fnt");
            if (message) {
                message->setScale(.42f);
                message->setWidth(285.f);
                message->setAlignment(kCCTextAlignmentCenter);
                message->setPosition({180.f, 112.f});
                m_mainLayer->addChild(message);
            }

            auto menu = CCMenu::create();
            menu->setPosition({180.f, 38.f});
            menu->setLayout(RowLayout::create()->setGap(12.f));

            auto dismiss = CCMenuItemExt::createSpriteExtra(
                ButtonSprite::create("Nah, I'm good", "goldFont.fnt", "GJ_button_01.png", .58f),
                [this](auto) { this->onClose(nullptr); });
            dismiss->setID("emi-discord-dismiss");

            auto join = CCMenuItemExt::createSpriteExtra(
                ButtonSprite::create("Join Discord", "goldFont.fnt", "GJ_button_01.png", .58f),
                [this](auto) {
                    utils::web::openLinkInBrowser("https://discord.gg/mxxRzQ8mBZ");
                    this->onClose(nullptr);
                });
            join->setID("emi-discord-join");

            menu->addChild(dismiss);
            menu->addChild(join);
            menu->updateLayout();
            m_mainLayer->addChild(menu);
            return true;
        }
    public:
        static DiscordPromptPopup* create() {
            auto ret = new DiscordPromptPopup();
            if (ret && ret->init()) {
                ret->autorelease();
                return ret;
            }
            delete ret;
            return nullptr;
        }
    };

    static void previewDiscordPrompt() {
        if (auto popup = DiscordPromptPopup::create()) popup->show();
    }

    static void showDiscordPrompt() {
        if (Mod::get()->getSavedValue<bool>("discord-prompt-shown", false)) return;
        if (auto popup = DiscordPromptPopup::create()) {
            Mod::get()->setSavedValue("discord-prompt-shown", true);
            popup->show();
        }
    }

    static void openManager(CCNode* refreshOwner = nullptr) {
        ensureOpenGeodeIndexSource();
        auto popup = IndexManagerPopup::create();
        if (!popup) return;
        auto usageCount = Mod::get()->getSavedValue<int>("index-manager-open-count", 0) + 1;
        Mod::get()->setSavedValue("index-manager-open-count", usageCount);
        if (usageCount >= 3 && !Mod::get()->getSavedValue<bool>("discord-prompt-shown", false)) {
            popup->addCleanupCallback([] {
                Loader::get()->queueInMainThread([] { showDiscordPrompt(); });
            });
        }
        if (refreshOwner) {
            popup->addCleanupCallback([owner = Ref(refreshOwner)] {
                if (!owner) return;
                if (auto reload = typeinfo_cast<CCMenuItem*>(owner->querySelector("right-actions-menu > reload-button"))) reload->activate();
            });
        }
        popup->show();
    }

    static void applySelectedIndex(std::string& url) {
        constexpr std::string_view officialAPI = "https://api.geode-sdk.org";
        constexpr std::string_view openGeodeAPI = "https://open-geode.ir";
        std::string endpoint = std::string(officialAPI);
        if (!Mod::get()->getSettingValue<bool>("use-geode-official") &&
            selected >= 0 && selected < static_cast<int>(sources.size())) {
            endpoint = sources[selected].apiURL;
        }

        // Open Geode Index's own interceptor runs at Stub priority and can
        // rewrite the host before EMI sees the request. Normalize both origins
        // here so EMI remains the final authority for the selected index.
        if (url.rfind(openGeodeAPI, 0) == 0) {
            auto logoPrefix = std::string(openGeodeAPI) + "/mod.logo.php?id=";
            auto updatesPath = std::string(openGeodeAPI) + "/mod.updates.php";
            if (url.rfind(logoPrefix, 0) == 0 &&
                endpoint != openGeodeAPI) {
                auto id = url.substr(logoPrefix.size());
                url = endpoint + "/v1/mods/" + id + "/logo";
                return;
            }
            if (url.rfind(updatesPath, 0) == 0 && endpoint != openGeodeAPI) {
                url = endpoint + "/v1/mods/updates";
                return;
            }
            url.replace(0, openGeodeAPI.size(), endpoint);
            return;
        }
        if (url.rfind(officialAPI, 0) == 0) {
            url.replace(0, officialAPI.size(), endpoint);
        }
    }

    static bool usesOpenGeodeEndpoint() {
        if (!Mod::get()->getSettingValue<bool>("use-geode-official") &&
            selected >= 0 && selected < static_cast<int>(sources.size())) {
            return sources[selected].apiURL == "https://open-geode.ir";
        }
        return false;
    }

    static void applyTargetGeodeVersion(web::WebRequest& req, std::string const& url) {
        constexpr std::string_view officialAPI = "https://api.geode-sdk.org";
        std::string activeAPI = std::string(officialAPI);
        if (!Mod::get()->getSettingValue<bool>("use-geode-official") &&
            selected >= 0 && selected < static_cast<int>(sources.size())) {
            activeAPI = sources[selected].apiURL;
        }
        // Never override Geode's own compatibility parameters when the official
        // API is active. Geode already supplies its installed loader version.
        if (activeAPI == officialAPI) return;
        auto modsEndpoint = activeAPI + "/v1/mods";
        if (url.rfind(modsEndpoint, 0) != 0) return;
        auto suffix = url.substr(modsEndpoint.size());
        if (!suffix.empty() && suffix.front() != '?') return;
        auto version = targetGeodeVersion();
        if (!Mod::get()->getSettingValue<bool>("override-index-target-versions") &&
            !Mod::get()->getSettingValue<bool>("use-geode-official") &&
            selected >= 0 && selected < static_cast<int>(sources.size()) &&
            !sources[selected].targetGeodeVersion.empty()) {
            version = sources[selected].targetGeodeVersion;
        }
        req.param("geode", version);
    }

    static void applyUnverified(web::WebRequest& req, std::string& url) {
        constexpr std::string_view officialAPI = "https://api.geode-sdk.org";
        std::string activeAPI = std::string(officialAPI);
        if (!Mod::get()->getSettingValue<bool>("use-geode-official") &&
            selected >= 0 && selected < static_cast<int>(sources.size())) {
            activeAPI = sources[selected].apiURL;
        }
        // The pending/unverified filter is an EMI custom-index feature only.
        // Do not alter requests to Geode Official.
        if (!unverified || activeAPI == officialAPI || url.rfind(activeAPI, 0) != 0) return;

        if (url == activeAPI + "/v1/mods") {
            req.param("status", "pending");
        }

        url = string::replace(url, "latest", string::replace(latestVersion, "v", ""));

        // Open Geode Index exposes pending mod logos through its PHP adapter.
        // Keep this special route scoped to that known implementation; other
        // custom indexes receive the native /logo route unchanged.
        if (url.find("/v1/mods/") != std::string::npos &&
            url.find("/logo") != std::string::npos &&
            usesOpenGeodeEndpoint()) {
            auto slash = url.find_last_of('/');
            auto beforeLogo = url.rfind('/', slash == std::string::npos ? 0 : slash - 1);
            if (beforeLogo != std::string::npos && slash != std::string::npos) {
                auto modID = url.substr(beforeLogo + 1, slash - beforeLogo - 1);
                url = "https://open-geode.ir/mod.logo.php?id=" + modID;
            }
        }
    }
}

class ModPopup : public FLAlertLayer {};
class FiltersPopup : public FLAlertLayer {};

class $modify(EvenMoreIndexesFilterHook, FLAlertLayer) {
    void setupForModPopup() {
        if (Ref ver = typeinfo_cast<CCLabelBMFont*>(
            this->querySelector("mod-stats-container > version > value-label")
        )) emi::latestVersion = ver->getString();
    }

    void setupForFiltersPopup() {
        addCleanupCallback([parent = Ref(this->getParent())] {
            if (!parent) return;
            if (auto reload = typeinfo_cast<CCMenuItem*>(parent->querySelector("right-actions-menu > reload-button"))) reload->activate();
        });
        // Open Geode Index v1.3.1 creates its Alt. Index row directly in
        // this popup's button menu: a toggler at (20,45) and a BMFont label
        // at (32,45). Its Unverified row is at y=20 and must remain untouched.
        // Take a snapshot first, then remove nodes after iteration so removing
        // one child cannot invalidate CCArrayExt's live traversal.
        bool hasAlternateIndex = false;
        std::vector<CCNode*> removeAlternateControls;
        if (m_buttonMenu) {
            for (auto child : CCArrayExt<CCNode*>(m_buttonMenu->getChildren())) {
                auto pos = child->getPosition();
                bool isAltLabel = false;
                if (auto label = typeinfo_cast<CCLabelBMFont*>(child)) {
                    isAltLabel = label->getString() == "Alt. Index";
                }
                // The upstream mod's row coordinates are part of its source
                // implementation. Match the slots as well as the label text,
                // so a different toggler subclass cannot leave the checkbox.
                bool isAltLabelSlot = std::abs(pos.x - 32.f) < 2.f && std::abs(pos.y - 45.f) < 2.f;
                bool isAltToggleSlot = std::abs(pos.x - 20.f) < 2.f && std::abs(pos.y - 45.f) < 2.f;
                if (isAltLabel || isAltLabelSlot || isAltToggleSlot) {
                    hasAlternateIndex = true;
                    removeAlternateControls.push_back(child);
                }
            }
            for (auto child : removeAlternateControls) {
                if (child && child->getParent() == m_buttonMenu) child->removeFromParent();
            }
        }
        // Be idempotent if another popup setup path already added our label.
        if (m_buttonMenu) {
            if (auto previous = m_buttonMenu->getChildByID("emi-alt-index-label")) {
                previous->removeFromParent();
            }
        }
        if (hasAlternateIndex) {
            auto indexLabel = CCLabelBMFont::create("Index", "bigFont.fnt");
            if (indexLabel) {
                indexLabel->setID("emi-alt-index-label");
                indexLabel->setScale(.325f);
                indexLabel->setAnchorPoint({0.f, .5f});
                indexLabel->setPosition({32.f, 45.f});
                m_buttonMenu->addChild(indexLabel);
            }
        } else {
            auto unv = CCMenuItemExt::createTogglerWithStandardSprites(.6f,
                [](CCMenuItemToggler*) {
                    emi::unverified = !emi::unverified;
                    emi::save();
                });
            unv->setID("emi-unverified-toggle");
            unv->toggle(emi::unverified);
            if (unv->m_offButton) unv->m_offButton->setZOrder(-1);
            if (unv->m_onButton) unv->m_onButton->setZOrder(1);
            unv->setPosition({20.f, 20.f});
            m_buttonMenu->addChild(unv);

            auto unvLabel = CCLabelBMFont::create("Unverified", "bigFont.fnt");
            unvLabel->setID("emi-unverified-label");
            unvLabel->setScale(.4f);
            unvLabel->setAnchorPoint({0.f, .5f});
            unvLabel->setPosition({32.f, 20.f});
            m_buttonMenu->addChild(unvLabel);
        }

        if (m_buttonMenu) {
            if (auto previous = m_buttonMenu->getChildByID("emi-indexes-entry")) {
                previous->removeFromParent();
            }
        }
        auto settingsIcon = CCSprite::createWithSpriteFrameName("GJ_optionsBtn_001.png");
        auto settings = CCMenuItemExt::createSpriteExtra(
            settingsIcon,
            [](auto) { emi::openManager(); });
        settings->setID("emi-indexes-entry");
        if (settingsIcon) settingsIcon->setScale(.38f);
        settings->m_scaleMultiplier = 1.32f;
        settings->setPosition(hasAlternateIndex ? ccp(20.f, 45.f) : ccp(95.f, 45.f));
        m_buttonMenu->addChild(settings);

    }

    void show() {
        FLAlertLayer::show();
        if (!CCScene::get()->querySelector("ModsLayer")) return;
        bool isFiltersPopup = typeinfo_cast<FiltersPopup*>(this) != nullptr;
        bool isModPopup = typeinfo_cast<ModPopup*>(this) != nullptr;
        // Open Geode Index hooks the same show() method. Defer our inspection
        // until all mods have finished adding their controls to the popup.
        Loader::get()->queueInMainThread([self = Ref(this), isFiltersPopup, isModPopup] {
            if (!self) return;
            // Queue a second time so every other FLAlertLayer::show hook has
            // returned and Open Geode Index has completed its setup callback.
            Loader::get()->queueInMainThread([self, isFiltersPopup, isModPopup] {
                if (!self) return;
                if (isFiltersPopup) self->setupForFiltersPopup();
                if (isModPopup) self->setupForModPopup();
            });
        });
    }
};

class $modify(EvenMoreIndexesModsLayerHook, CCLayer) {
    void onEnter() {
        CCLayer::onEnter();
#if defined(GEODE_IS_ANDROID) || defined(GEODE_IS_MACOS)
        if (this->getID() == "MenuLayer") {
            Loader::get()->queueInMainThread([] { emi::showUnsupportedPlatformNotice(); });
        }
#endif
        if (this->getID() != "ModsLayer") return;
        if (!Mod::get()->getSettingValue<bool>("quick-access-button")) return;
        auto menu = typeinfo_cast<CCMenu*>(this->querySelector("right-actions-menu"));
        auto reload = typeinfo_cast<CCMenuItem*>(this->querySelector("right-actions-menu > reload-button"));
        if (!menu || !reload || menu->getChildByID("emi-mods-layer-entry")) return;
        auto icon = CCSprite::createWithSpriteFrameName("GJ_optionsBtn_001.png");
        auto entry = CCMenuItemExt::createSpriteExtra(icon, [this](auto) { emi::openManager(this); });
        entry->setID("emi-mods-layer-entry");
        if (icon) icon->setScale(.58f);
        entry->m_scaleMultiplier = 1.2f;
        entry->setPosition(reload->getPosition() + ccp(0.f, 34.f));
        menu->addChild(entry);
    }
};
$on_mod(Loaded) {
    auto scale = CCDirector::sharedDirector()->getContentScaleFactor();
    auto suffix = scale >= 3.f ? "-uhd" : scale >= 1.5f ? "-hd" : "";
    CCSpriteFrameCache::sharedSpriteFrameCache()->addSpriteFramesWithFile(
        fmt::format("GJ_GameSheet03{}.plist", suffix).c_str());
    CCSpriteFrameCache::sharedSpriteFrameCache()->addSpriteFramesWithFile(
        fmt::format("GJ_GameSheet04{}.plist", suffix).c_str());
    CCSpriteFrameCache::sharedSpriteFrameCache()->addSpriteFramesWithFile(
        fmt::format("GJ_ParticleSheet{}.plist", suffix).c_str());
    emi::load();
    web::WebRequestInterceptEvent().listen(
        [](std::string_view, web::WebRequest& req) {
            std::string url = req.getUrl().data();
            if (url.find("emi-internal-check=1") != std::string::npos) {
                return ListenerResult::Propagate;
            }
            if (url.rfind("https://api.geode-sdk.org", 0) == 0) {
                req.header("X-Upstream-Url", url);
            }
            emi::applySelectedIndex(url);
            emi::applyTargetGeodeVersion(req, url);
            emi::applyUnverified(req, url);
            req.url(url);
            return ListenerResult::Propagate;
        },
        Priority::VeryLate
    ).leak();
}
