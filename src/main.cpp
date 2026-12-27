#include <Geode/Geode.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/ui/ScrollLayer.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/general.hpp>
#include <Geode/modify/FLAlertLayer.hpp>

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

    static void save() {
        std::ostringstream out;
        for (auto const& source : sources) {
            auto name = source.name;
            auto apiURL = source.apiURL;
            std::replace(name.begin(), name.end(), '\t', ' ');
            std::replace(name.begin(), name.end(), '\n', ' ');
            std::replace(apiURL.begin(), apiURL.end(), '\t', ' ');
            std::replace(apiURL.begin(), apiURL.end(), '\n', ' ');
            out << name << '\t' << apiURL << '\t' << (source.pinned ? "1" : "0") << '\t' << source.unpinnedPosition << '\n';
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
            std::string name, apiURL, pin, unpinnedPosition;
            if (!std::getline(row, name, '\t') || !std::getline(row, apiURL, '\t')) continue;
            std::getline(row, pin, '\t');
            std::getline(row, unpinnedPosition);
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
                sources.push_back({name, apiURL, pin == "1", restorePosition});
            }
        }
        if (sources.empty()) {
            sources.push_back({
                "Geode Official",
                "https://api.geode-sdk.org",
                true
            });
        }
        selected = Mod::get()->getSavedValue<int>("selected-source", 0);
        if (selected < 0 || selected >= static_cast<int>(sources.size())) selected = 0;
        enabled = Mod::get()->getSavedValue<bool>("even-more-enabled", false);
        unverified = Mod::get()->getSavedValue<bool>("unverified-enabled", false);
        ensureOpenGeodeIndexSource();
    }

    static void ensureOpenGeodeIndexSource() {
        if (!Loader::get()->isModInstalled("lil2kki.open-geode-index-2.2091")) return;

        auto selectedURL = selected >= 0 && selected < static_cast<int>(sources.size())
            ? sources[selected].apiURL : std::string{};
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
        if (auto ogi = Loader::get()->getLoadedMod("lil2kki.open-geode-index-2.2091")) {
            ogi->setSavedValue("alt-index-enabled", false);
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
                << '\t' << source.unpinnedPosition << '\n';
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
            std::string name, url, pin, position;
            if (!std::getline(row, name, '\t') || !std::getline(row, url, '\t')) return false;
            std::getline(row, pin, '\t');
            std::getline(row, position);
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
            parsed.push_back({name, url, pin == "1", restorePosition});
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
        auto detail = health.detail.empty() ? "No additional transport error was reported." : health.detail;
        FLAlertLayer::create("Health Details",
            fmt::format("{}\n{}\nStatus: {}\nHTTP response: {}\nResponse time: {} ms\n\n{}",
                source.name, source.apiURL, health.state,
                health.httpCode == 0 ? "No response" : std::to_string(health.httpCode),
                health.durationMs, detail),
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

    class SourceEditorPopup : public Popup {
        TextInput* m_name = nullptr;
        TextInput* m_repo = nullptr;
        TextInput* m_priority = nullptr;
        int m_editIndex = -1;
        std::function<void()> m_onSaved;
        std::string m_originalName;
        std::string m_originalRepo;
        std::string m_originalPriority;
        bool m_allowClose = false;

        bool init(int editIndex, std::function<void()> onSaved) {
            if (!Popup::init(330.f, 250.f)) return false;
            m_editIndex = editIndex;
            m_onSaved = std::move(onSaved);
            bool editing = editIndex >= 0 && editIndex < static_cast<int>(sources.size());
            setTitle(editing ? "Edit Index" : "Add Index");
            auto center = m_mainLayer->getContentWidth() / 2.f;

            m_name = TextInput::create(270.f, "Display name");
            m_name->setLabel("Name:");
            m_name->getCaptionLabel()->setFont("goldFont.fnt");
            m_name->setMaxCharCount(64);
            m_name->setPosition({center, 174.f});
            m_mainLayer->addChild(m_name);

            m_repo = TextInput::create(270.f, "https://index.example.com");
            m_repo->setLabel("API URL:");
            m_repo->getCaptionLabel()->setFont("goldFont.fnt");
            m_repo->setCommonFilter(CommonFilter::Text);
            m_repo->setMaxCharCount(256);
            m_repo->setPosition({center, 112.f});
            m_mainLayer->addChild(m_repo);

            m_priority = TextInput::create(90.f, "1");
            m_priority->setLabel("Priority:");
            m_priority->getCaptionLabel()->setFont("goldFont.fnt");
            m_priority->setCommonFilter(CommonFilter::Uint);
            m_priority->setPosition({center - 90.f, 50.f});
            m_mainLayer->addChild(m_priority);

            if (editing) {
                m_name->setString(sources[editIndex].name);
                m_repo->setString(sources[editIndex].apiURL);
                m_priority->setString(std::to_string(editIndex + 1));
            } else {
                m_priority->setString(std::to_string(sources.size() + 1));
            }
            m_originalName = m_name->getString();
            m_originalRepo = m_repo->getString();
            m_originalPriority = m_priority->getString();

            auto menu = CCMenu::create();
            menu->setPosition({center + 65.f, 50.f});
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
                auto source = sources[m_editIndex];
                sources.erase(sources.begin() + m_editIndex);
                sources.insert(sources.begin() + (priority - 1), source);
                if (selected == m_editIndex) selected = priority - 1;
                else if (selected > m_editIndex && selected < priority) --selected;
                else if (selected < m_editIndex && selected >= priority - 1) ++selected;
            } else {
                sources.insert(sources.begin() + (priority - 1), {name, apiURL, false});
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
                m_priority->getString() != m_originalPriority;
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


    class BulkEditPopup : public Popup {
        std::vector<TextInput*> m_names;
        std::vector<TextInput*> m_repos;
        std::vector<IndexSource> m_original;
        std::function<void()> m_onSaved;
        bool m_allowClose = false;

        bool init(std::function<void()> onSaved) {
            if (!Popup::init(440.f, 300.f)) return false;
            m_onSaved = std::move(onSaved);
            m_original = sources;
            setTitle("Edit Indexes");
            auto center = m_mainLayer->getContentWidth() / 2.f;

            auto scroll = ScrollLayer::create(CCSize{320.f, 170.f}, true, true);
            scroll->setPosition({180.f, 149.f});
            scroll->setID("emi-edit-scroll-frame");
            scroll->m_contentLayer->setPosition({0.f, 111.f});
            scroll->m_contentLayer->setID("emi-edit-scroll-content");
            scroll->m_contentLayer->setLayout(
                ColumnLayout::create()->setGap(8.f)->setAxisReverse(true)
            );

            for (size_t i = 0; i < sources.size(); ++i) {
                auto row = CCNode::create();
                row->setContentSize({390.f, 76.f});
                row->setID(fmt::format("emi-edit-row-{}", i));

                auto number = CCLabelBMFont::create(
                    fmt::format("#{}", i + 1).c_str(), "goldFont.fnt"
                );
                number->setScale(.42f);
                number->setAnchorPoint({0.f, .5f});
                number->setPosition({4.f, 63.f});
                row->addChild(number);

                auto name = TextInput::create(365.f, "Display name");
                name->setID(fmt::format("emi-edit-name-{}", i));
                name->setLabel("Name:");
                name->getCaptionLabel()->setFont("goldFont.fnt");
                name->getCaptionLabel()->setFont("goldFont.fnt");
                name->setMaxCharCount(64);
                name->setString(sources[i].name);
                name->setPosition({195.f, 48.f});
                row->addChild(name);

                auto apiURL = TextInput::create(365.f, "https://index.example.com");
                apiURL->setID(fmt::format("emi-edit-api-{}", i));
                apiURL->setLabel("API URL:");
                apiURL->getCaptionLabel()->setFont("goldFont.fnt");
                apiURL->setMaxCharCount(256);
                apiURL->setCommonFilter(CommonFilter::Text);
                apiURL->setString(sources[i].apiURL);
                apiURL->setPosition({195.f, 12.f});
                row->addChild(apiURL);

                m_names.push_back(name);
                m_repos.push_back(apiURL);
                scroll->m_contentLayer->addChild(row);
            }
            scroll->m_contentLayer->updateLayout();
            m_mainLayer->addChild(scroll);

            auto footer = CCMenu::create();
            footer->setPosition({center, 27.f});
            footer->setLayout(RowLayout::create()->setGap(14.f));
            footer->addChild(CCMenuItemExt::createSpriteExtra(
                ButtonSprite::create("Cancel", "goldFont.fnt", "GJ_button_01.png", .6f),
                [this](auto) { onClose(nullptr); }
            ));
            footer->addChild(CCMenuItemExt::createSpriteExtra(
                ButtonSprite::create("Save", "goldFont.fnt", "GJ_button_01.png", .6f),
                [this](auto) { saveAll(); }
            ));
            footer->updateLayout();
            m_mainLayer->addChild(footer);
            return true;
        }

        void saveAll() {
            std::vector<IndexSource> updated = sources;
            std::unordered_set<std::string> seen;
            for (size_t i = 0; i < updated.size(); ++i) {
                auto name = trim(m_names[i]->getString());
                auto apiURL = normalizeAPIBaseURL(m_repos[i]->getString());
                auto key = apiURL;
                std::transform(key.begin(), key.end(), key.begin(),
                    [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (name.empty() || name.size() > 64 || apiURL.empty()) {
                    FLAlertLayer::create("Invalid Index", fmt::format("Index #{} needs a name and a valid HTTPS API base URL.", i + 1), "OK")->show();
                    return;
                }
                if (!seen.insert(key).second) {
                    FLAlertLayer::create("Duplicate Index", fmt::format("Index #{} uses an API endpoint that is already listed.", i + 1), "OK")->show();
                    return;
                }
                updated[i].name = name;
                updated[i].apiURL = apiURL;
            }
            sources = std::move(updated);
            save();
            m_allowClose = true;
            Popup::onClose(nullptr);
            if (m_onSaved) m_onSaved();
        }

        bool hasChanges() const {
            if (m_names.size() != m_original.size() || m_repos.size() != m_original.size()) return true;
            for (size_t i = 0; i < m_original.size(); ++i) {
                if (m_names[i]->getString() != m_original[i].name ||
                    m_repos[i]->getString() != m_original[i].apiURL) return true;
            }
            return false;
        }

        void onClose(CCObject* sender) override {
            if (m_allowClose || m_names.empty()) {
                Popup::onClose(sender);
                return;
            }
            if (!hasChanges()) {
                Popup::onClose(sender);
                return;
            }
            createQuickPopup(
                "Unsaved Changes",
                "You have unsaved changes. Do you want to keep editing or discard them?",
                "Keep Editing", "Discard",
                [this](FLAlertLayer*, bool discard) {
                    if (!discard) return;
                    m_allowClose = true;
                    Popup::onClose(nullptr);
                }
            );
        }

    public:
        static BulkEditPopup* create(std::function<void()> onSaved) {
            auto ret = new BulkEditPopup();
            if (ret && ret->init(std::move(onSaved))) {
                ret->autorelease();
                return ret;
            }
            delete ret;
            return nullptr;
        }
    };

    // Index favicons are served as ICO files. Cocos cannot decode ICO
    // containers directly, so unwrap the largest embedded image (PNG or
    // 32-bit DIB) and upload it as a regular Cocos texture.
    static void loadSourceIcon(CCNode* row, std::string iconURL) {
        Ref<CCNode> rowRef = row;
        async::spawn(
            web::WebRequest().timeout(asp::Duration::fromSecs(10)).get(iconURL),
            [rowRef](web::WebResponse response) {
                if (!rowRef || !response.ok()) return;
                auto const& bytes = response.data();
                if (bytes.size() < 22) return;

                auto read16 = [&](size_t at) -> std::uint16_t {
                    return static_cast<std::uint16_t>(bytes[at]) |
                        (static_cast<std::uint16_t>(bytes[at + 1]) << 8);
                };
                auto read32 = [&](size_t at) -> std::uint32_t {
                    return static_cast<std::uint32_t>(bytes[at]) |
                        (static_cast<std::uint32_t>(bytes[at + 1]) << 8) |
                        (static_cast<std::uint32_t>(bytes[at + 2]) << 16) |
                        (static_cast<std::uint32_t>(bytes[at + 3]) << 24);
                };
                if (read16(0) != 0 || read16(2) != 1) return;
                auto count = read16(4);
                if (!count || bytes.size() < 6 + static_cast<size_t>(count) * 16) return;

                size_t bestEntry = 6;
                unsigned bestArea = 0;
                for (size_t n = 0; n < count; ++n) {
                    auto entry = 6 + n * 16;
                    unsigned width = bytes[entry] ? bytes[entry] : 256;
                    unsigned height = bytes[entry + 1] ? bytes[entry + 1] : 256;
                    auto area = width * height;
                    if (area > bestArea) {
                        bestArea = area;
                        bestEntry = entry;
                    }
                }

                auto imageLength = read32(bestEntry + 8);
                auto imageOffset = read32(bestEntry + 12);
                if (!imageLength || imageOffset > bytes.size() ||
                    imageLength > bytes.size() - imageOffset) return;

                auto imageData = bytes.data() + imageOffset;
                CCImage* image = new CCImage();
                bool loaded = false;
                static constexpr unsigned char pngSignature[] = {
                    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A
                };
                if (imageLength >= sizeof(pngSignature) &&
                    std::equal(std::begin(pngSignature), std::end(pngSignature), imageData)) {
                    loaded = image->initWithImageData(
                        const_cast<std::uint8_t*>(imageData),
                        static_cast<int>(imageLength), CCImage::kFmtPng
                    );
                } else if (imageLength >= 40) {
                    auto headerSize = read32(imageOffset);
                    auto width = static_cast<std::int32_t>(read32(imageOffset + 4));
                    auto doubledHeight = static_cast<std::int32_t>(read32(imageOffset + 8));
                    auto bitDepth = read16(imageOffset + 14);
                    auto compression = read32(imageOffset + 16);
                    auto height = doubledHeight / 2;
                    if (headerSize >= 40 && width > 0 && height > 0 &&
                        width <= 512 && height <= 512 && bitDepth == 32 && compression == 0) {
                        auto pixelOffset = static_cast<size_t>(imageOffset) + headerSize;
                        auto pixelBytes = static_cast<size_t>(width) * height * 4;
                        if (pixelOffset <= bytes.size() && pixelBytes <= bytes.size() - pixelOffset) {
                            std::vector<std::uint8_t> rgba(pixelBytes);
                            for (int y = 0; y < height; ++y) {
                                auto sourceY = height - 1 - y;
                                for (int x = 0; x < width; ++x) {
                                    auto src = pixelOffset + (static_cast<size_t>(sourceY) * width + x) * 4;
                                    auto dst = (static_cast<size_t>(y) * width + x) * 4;
                                    rgba[dst] = bytes[src + 2];
                                    rgba[dst + 1] = bytes[src + 1];
                                    rgba[dst + 2] = bytes[src];
                                    rgba[dst + 3] = bytes[src + 3];
                                }
                            }
                            loaded = image->initWithImageData(
                                rgba.data(), static_cast<int>(rgba.size()),
                                CCImage::kFmtRawData, width, height, 8
                            );
                        }
                    }
                }

                if (!loaded) {
                    image->release();
                    return;
                }
                auto texture = new CCTexture2D();
                if (!texture->initWithImage(image)) {
                    texture->release();
                    image->release();
                    return;
                }
                auto sprite = CCSprite::createWithTexture(texture);
                texture->release();
                auto width = image->getWidth();
                auto height = image->getHeight();
                image->release();
                if (!sprite) return;
                sprite->setPosition({13.f, 13.f});
                auto maxDimension = std::max(width, height);
                if (maxDimension > 0) sprite->setScale(18.f / maxDimension);
                rowRef->addChild(sprite, 2);
            }
        );
    }

    static std::string buildDiagnosticsReport() {
        std::ostringstream out;
        out << "Even More Indexes diagnostics\n";
        out << "Custom index routing: " << (enabled ? "enabled" : "disabled") << "\n";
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

    class IndexToolsPopup : public Popup {
        bool init() {
            if (!Popup::init(360.f, 450.f)) return false;
            setTitle("Index Tools");
            size_t online = 0, partial = 0, offline = 0, invalid = 0, unchecked = 0;
            for (auto const& source : sources) {
                auto report = healthReports.find(source.apiURL);
                if (report == healthReports.end()) ++unchecked;
                else if (report->second.state == "Online") ++online;
                else if (report->second.state == "Partial") ++partial;
                else if (report->second.state == "Offline") ++offline;
                else if (report->second.state == "Invalid") ++invalid;
                else ++unchecked;
            }
            auto summary = CCLabelBMFont::create(
                fmt::format("{} sources | {} online | {} partial\n{} offline | {} invalid | {} unchecked",
                    sources.size(), online, partial, offline, invalid, unchecked).c_str(),
                "bigFont.fnt");
            summary->setAlignment(kCCTextAlignmentCenter);
            summary->setScale(.38f);
            summary->setPosition({180.f, 395.f});
            summary->setID("emi-tools-health-summary");
            m_mainLayer->addChild(summary);

            auto addButton = [&](char const* label, float x, float y, std::function<void()> callback) {
                auto item = CCMenuItemExt::createSpriteExtra(
                    ButtonSprite::create(label, "goldFont.fnt", "GJ_button_01.png", .48f),
                    [callback = std::move(callback)](auto) { callback(); });
                auto menu = CCMenu::create();
                menu->setPosition({x, y});
                menu->addChild(item);
                m_mainLayer->addChild(menu);
            };
            addButton("Copy Diagnostics", 105.f, 355.f, [] { copyDiagnosticsReport(); });
            addButton("Remove Unavailable", 255.f, 355.f, [] { removeUnavailableSources(); });
            addButton("Copy Selected Source", 105.f, 315.f, [] { copySelectedSource(); });
            addButton("Import Clipboard URL", 255.f, 315.f, [] { addSourceFromClipboard(); });
            addButton("Add Example Index", 105.f, 275.f, [] {
                addPreset("EMI Example Index", "https://emi-index.0ccularpixel.workers.dev");
            });
            addButton("Add Open Geode", 255.f, 275.f, [] {
                addPreset("Open Geode Index", "https://open-geode.ir");
            });
            addButton("Active Health", 105.f, 235.f, [] { showSelectedHealth(); });
            addButton("Open Active API", 255.f, 235.f, [] { openActiveAPI(); });
            addButton("Sort A-Z", 105.f, 195.f, [] { sortSourcesAlphabetically(); });
            addButton("Sort by Health", 255.f, 195.f, [] { sortSourcesByHealth(); });
            addButton("Pin Online", 105.f, 155.f, [] { pinOnlineSources(); });
            addButton("Pin Selected", 255.f, 155.f, [] { pinSelectedSource(true); });
            addButton("Unpin Selected", 105.f, 115.f, [] { pinSelectedSource(false); });
            addButton("Move Selected Top", 255.f, 115.f, [] { moveSelectedToGroupTop(); });
            addButton("Unpin All", 105.f, 75.f, [] { unpinAllSources(); });
            addButton("Use Geode Official", 255.f, 75.f, [] { selectOfficialSource(); });
            addButton("Enable Selected", 105.f, 35.f, [] { enableSelectedSource(); });
            addButton("Disable Custom", 255.f, 35.f, [] { disableCustomRouting(); });
            return true;
        }
    public:
        static IndexToolsPopup* create() {
            auto ret = new IndexToolsPopup();
            if (ret && ret->init()) {
                ret->autorelease();
                return ret;
            }
            delete ret;
            return nullptr;
        }
    };

    class IndexInfoPopup : public Popup {
        bool init() {
            if (!Popup::init(360.f, 280.f)) return false;
            setTitle("Index Information");
            auto center = m_mainLayer->getContentWidth() / 2.f;
            auto addOption = [&](char const* label, float y, char const* title, char const* body) {
                auto item = CCMenuItemExt::createSpriteExtra(
                    ButtonSprite::create(label, "goldFont.fnt", "GJ_button_01.png", .62f),
                    [title = std::string(title), body = std::string(body)](auto) {
                        FLAlertLayer::create(title.c_str(), body.c_str(), "OK")->show();
                    }
                );
                auto menu = CCMenu::create();
                menu->setPosition({center, y});
                menu->addChild(item);
                m_mainLayer->addChild(menu);
            };
            addOption("Health Checks", 196.f, "Index Health",
                "The health checker requests a small mod-list response from each index.\n\n"
                "<cg>Online</c>: the API responded and has registered mods.\n"
                "<co>Partial</c>: reachable, but empty or reporting an API error.\n"
                "<cr>Offline</c>: no response before the timeout.\n"
                "<c-AAAAAA>Invalid</c>: the response is not a compatible Geode API.\n"
                "<c-AAAAAA>Paused</c>: health checks are disabled in mod settings.\n\n"
                "Use Refresh to run the checks again. The timeout can be adjusted in Settings.");
            addOption("Managing Indexes", 156.f, "Managing Indexes",
                "Use the checkbox to choose the active index. Add creates a new API source; Edit changes its name or API URL; Delete removes it.\n\n"
                "The active source is used when the Custom toggle is enabled in the Filters menu.");
            addOption("Pins & Priority", 116.f, "Pins & Priority",
                "Pinned indexes stay above unpinned indexes. Pinning moves a source into the pinned group; unpinning restores its previous unpinned position.\n\n"
                "Use the arrow buttons to reorder indexes within their priority group.");
            addOption("Compatibility", 76.f, "Index Compatibility",
                "Indexes must expose a Geode-compatible API at their HTTPS origin. Enter the API base URL only, for example: https://index.example.com\n\n"
                "A website URL, repository URL, or URL containing an API path is not a valid API base URL.");

            auto actions = CCMenu::create();
            actions->setPosition({center, 42.f});
            actions->setLayout(RowLayout::create()->setGap(5.f));
            actions->addChild(CCMenuItemExt::createSpriteExtra(
                ButtonSprite::create("Open API", "goldFont.fnt", "GJ_button_01.png", .44f),
                [](auto) { openActiveAPI(); }));
            actions->addChild(CCMenuItemExt::createSpriteExtra(
                ButtonSprite::create("Copy URL", "goldFont.fnt", "GJ_button_01.png", .44f),
                [](auto) { copyActiveURL(); }));
            actions->addChild(CCMenuItemExt::createSpriteExtra(
                ButtonSprite::create("Export", "goldFont.fnt", "GJ_button_01.png", .44f),
                [](auto) { exportBackup(); }));
            actions->addChild(CCMenuItemExt::createSpriteExtra(
                ButtonSprite::create("Restore", "goldFont.fnt", "GJ_button_01.png", .44f),
                [](auto) { restoreBackup(); }));
            actions->updateLayout();
            m_mainLayer->addChild(actions);

            auto presets = CCMenu::create();
            presets->setPosition({center, 15.f});
            presets->setLayout(RowLayout::create()->setGap(8.f));
            presets->addChild(CCMenuItemExt::createSpriteExtra(
                ButtonSprite::create("Add Geode Official", "goldFont.fnt", "GJ_button_01.png", .46f),
                [](auto) { addPreset("Geode Official", "https://api.geode-sdk.org"); }));
            presets->addChild(CCMenuItemExt::createSpriteExtra(
                ButtonSprite::create("Add Open Geode", "goldFont.fnt", "GJ_button_01.png", .46f),
                [](auto) { addPreset("Open Geode Index", "https://open-geode.ir"); }));
            presets->addChild(CCMenuItemExt::createSpriteExtra(
                ButtonSprite::create("Health Details", "goldFont.fnt", "GJ_button_01.png", .46f),
                [](auto) { showSelectedHealth(); }));
            presets->updateLayout();
            m_mainLayer->addChild(presets);
            return true;
        }
    public:
        static IndexInfoPopup* create() {
            auto ret = new IndexInfoPopup();
            if (ret && ret->init()) {
                ret->autorelease();
                return ret;
            }
            delete ret;
            return nullptr;
        }
    };

    class IndexManagerPopup : public Popup {
        ScrollLayer* m_list = nullptr;
        NineSlice* m_listBackground = nullptr;
        CCMenu* m_footer = nullptr;
        bool m_editMode = false;
        std::vector<TextInput*> m_editNames;
        std::vector<TextInput*> m_editURLs;
        std::vector<IndexSource> m_editOriginal;
        int m_editOriginalSelected = 0;

        void refresh() {
            save();
            rebuildList();
        }

        void rebuildList() {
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
            listBackground->setContentSize({380.f, 170.f});
            listBackground->setPosition({210.f, 149.f});
            listBackground->setColor({92, 64, 43});
            listBackground->setOpacity(245);
            listBackground->setID("emi-index-scroll-background");
            m_mainLayer->addChild(listBackground, 1);
            m_listBackground = listBackground;
        }
        auto list = ScrollLayer::create(CCSize{380.f, 170.f}, true, true);
        list->setPosition({210.f, 149.f});
        list->setID("emi-index-scroll-frame");
        auto listStencil = NineSlice::create("geode.loader/black-square.png");
        if (listStencil) {
            listStencil->setContentSize({380.f, 170.f});
            list->setStencil(listStencil);
        }
        list->m_contentLayer->setPosition({0.f, 78.f});
        list->m_contentLayer->setContentWidth(380.f);
        list->m_contentLayer->setAnchorPoint({0.f, 0.f});
        list->m_contentLayer->setID("emi-index-scroll-content");
        list->m_contentLayer->setLayout(ScrollLayer::createDefaultListLayout(7.f));

        for (size_t i = 0; i < sources.size(); ++i) {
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
            loadSourceIcon(row, sources[i].apiURL + "/favicon.ico");

            auto statusLabel = CCLabelBMFont::create("Checking", "bigFont.fnt");
            statusLabel->setID(fmt::format("emi-index-status-{}", i));
            statusLabel->setScale(.30f);
            statusLabel->setAnchorPoint({0.f, .5f});
            statusLabel->setPosition({171.f, 13.f});
            statusLabel->setVisible(Mod::get()->getSettingValue<bool>("show-status-labels"));
            statusLabel->setColor({235, 175, 65});
            row->addChild(statusLabel);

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
            Ref<CCDrawNode> statusInnerRef = statusInner;
            if (Mod::get()->getSettingValue<bool>("check-index-health")) async::spawn(
                web::WebRequest().timeout(asp::Duration::fromSecs(
                    Mod::get()->getSettingValue<int>("health-check-timeout")
                )).get(statusURL),
                [statusLabelRef, statusInnerRef, checkedURL, requestStarted](web::WebResponse response) {
                    if (!statusLabelRef || !statusInnerRef) return;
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
                    statusLabel->setColor(textColor);
                    statusInner->drawDot({0.f, 0.f}, 2.4f, dotColor);
                    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - requestStarted
                    ).count();
                    healthReports[checkedURL] = {
                        state, response.code(), elapsed, std::string(response.errorMessage())
                    };
                }
            );
            else {
                healthReports[checkedURL] = {
                    "Paused", 0, 0, "Health checks are disabled in EMI settings."
                };
                statusLabel->setString("Paused");
                statusLabel->setColor({155, 155, 155});
                statusInner->clear();
                statusInner->drawDot({0.f, 0.f}, 2.4f, ccc4f(0.48f, 0.48f, 0.48f, 1.f));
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
            CCNode* editIcon = CCSprite::createWithSpriteFrameName("GJ_editBtn_001.png");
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
            edit->m_scaleMultiplier = 1.28f;
            edit->setPosition({338.f, 13.f});
            controls->addChild(edit);

            // Original UI used the loader atlas frame lookup, not a mod-resource lookup.
            // Vanilla delete button from GJ_GameSheet03-uhd.plist.
            CCNode* deleteIcon = CCSprite::createWithSpriteFrameName("GJ_deleteBtn_001.png");
            auto remove = CCMenuItemExt::createSpriteExtra(deleteIcon, [this, i](auto) {
                if (i >= sources.size()) return;
                createQuickPopup(
                    "Delete Index",
                    fmt::format("Are you sure you want to delete {} from your index list?", sources[i].name),
                    "Cancel", "Delete",
                    [this, i](FLAlertLayer*, bool confirmed) {
                        if (!confirmed || i >= sources.size()) return;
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
                    }
                );
            });
            remove->setID(fmt::format("emi-index-delete-{}", i));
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
            if (m_footer) {
                m_mainLayer->removeChild(m_footer, true);
                m_footer = nullptr;
            }
            if (auto addMenu = m_mainLayer->getChildByID("emi-index-add-menu")) {
                m_mainLayer->removeChild(addMenu, true);
            }
            if (auto refreshMenu = m_mainLayer->getChildByID("emi-index-refresh-menu")) {
                m_mainLayer->removeChild(refreshMenu, true);
            }
            if (auto settingsMenu = m_mainLayer->getChildByID("emi-index-settings-menu")) {
                m_mainLayer->removeChild(settingsMenu, true);
            }
            if (auto infoMenu = m_mainLayer->getChildByID("emi-index-info-menu")) {
                m_mainLayer->removeChild(infoMenu, true);
            }
            if (auto toolsMenu = m_mainLayer->getChildByID("emi-index-tools-menu")) {
                m_mainLayer->removeChild(toolsMenu, true);
            }
            if (auto bulkMenu = m_mainLayer->getChildByID("emi-index-bulk-menu")) {
                m_mainLayer->removeChild(bulkMenu, true);
            }
            auto footer = CCMenu::create();
            footer->setID("emi-index-manager-footer");
            footer->setPosition({m_mainLayer->getContentWidth() / 2.f, 22.f});
            footer->setLayout(RowLayout::create()->setGap(12.f));
            if (m_editMode) {
                footer->addChild(CCMenuItemExt::createSpriteExtra(
                    ButtonSprite::create("Cancel", "goldFont.fnt", "GJ_button_01.png", .6f),
                    [this](auto) { cancelEdit(); }));
                footer->addChild(CCMenuItemExt::createSpriteExtra(
                    ButtonSprite::create("Save", "goldFont.fnt", "GJ_button_01.png", .6f),
                    [this](auto) { saveEdits(); }));
            } else {
                // The popup's built-in close control is the only close button.
                // Add and refresh are separate native icon buttons below.
            }
            footer->updateLayout();
            m_mainLayer->addChild(footer);
            m_footer = footer;

            if (!m_editMode) {
                // Keep Add at the bottom-right and Refresh at the bottom-left;
                // they are independent buttons rather than a combined right-side group.
                auto bulkMenu = CCMenu::create();
                bulkMenu->setID("emi-index-bulk-menu");
                bulkMenu->setPosition({388.f, 7.f});
                auto bulkIcon = CCSprite::createWithSpriteFrameName("GJ_editBtn_001.png");
                auto bulk = CCMenuItemExt::createSpriteExtra(bulkIcon, [this](auto) {
                    auto popup = BulkEditPopup::create([this] { refresh(); });
                    if (popup) popup->show();
                });
                bulk->setID("emi-index-bulk-edit");
                if (bulkIcon) bulkIcon->setScale(.34f);
                bulk->m_scaleMultiplier = 1.25f;
                bulkMenu->addChild(bulk);
                m_mainLayer->addChild(bulkMenu);

                auto addMenu = CCMenu::create();
                addMenu->setID("emi-index-add-menu");
                addMenu->setPosition({417.f, 7.f});
                CCNode* addIcon = CCSprite::createWithSpriteFrameName("geode.loader/file-add.png");
                auto add = CCMenuItemExt::createSpriteExtra(addIcon, [this](auto) {
                    auto editor = SourceEditorPopup::create(-1, [this] {
                        refresh();
                    });
                    if (editor) editor->show();
                });
                add->setID("emi-index-add");
                // Keep the menu item at its base scale so the press animation can
                // return cleanly; apply the visual size to the icon itself.
                addIcon->setScale(1.35f);
                add->m_scaleMultiplier = 1.32f;
                addMenu->addChild(add);
                m_mainLayer->addChild(addMenu);

                auto refreshMenu = CCMenu::create();
                refreshMenu->setID("emi-index-refresh-menu");
                refreshMenu->setPosition({5.f, 12.f});
                CCNode* refreshIcon = CCSprite::createWithSpriteFrameName("GJ_updateBtn_001.png");
                if (!refreshIcon) refreshIcon = CCSprite::createWithSpriteFrameName("GJ_reloadBtn_001.png");
                auto reload = CCMenuItemExt::createSpriteExtra(refreshIcon, [this](auto) {
                    refresh();
                });
                reload->setID("emi-index-refresh");
                // Keep the menu item at its base scale so the press animation can
                // return cleanly; apply the visual size to the icon itself.
                refreshIcon->setScale(1.06f);
                reload->m_scaleMultiplier = 1.32f;
                refreshMenu->addChild(reload);
                m_mainLayer->addChild(refreshMenu);

                auto settingsMenu = CCMenu::create();
                settingsMenu->setID("emi-index-settings-menu");
                settingsMenu->setPosition({22.f, 12.f});
                auto settingsIcon = CCSprite::createWithSpriteFrameName("GJ_optionsBtn_001.png");
                auto settings = CCMenuItemExt::createSpriteExtra(settingsIcon, [](auto) {
                    openSettingsPopup(Mod::get());
                });
                settings->setID("emi-index-settings");
                settingsIcon->setScale(1.f);
                settings->m_scaleMultiplier = 1.32f;
                settingsMenu->addChild(settings);
                m_mainLayer->addChild(settingsMenu);

                auto infoMenu = CCMenu::create();
                infoMenu->setID("emi-index-info-menu");
                infoMenu->setPosition({47.f, 24.f});
                // Use the blue information glyph rather than the generic help icon.
                auto infoIcon = CCSprite::createWithSpriteFrameName("GJ_infoBtn_001.png");
                auto info = CCMenuItemExt::createSpriteExtra(infoIcon, [](auto) {
                    auto popup = IndexInfoPopup::create();
                    if (popup) popup->show();
                });
                info->setID("emi-index-info");
                info->setScale(.39f);
                info->m_scaleMultiplier = 1.25f;
                infoMenu->addChild(info);
                m_mainLayer->addChild(infoMenu);

                auto toolsMenu = CCMenu::create();
                toolsMenu->setID("emi-index-tools-menu");
                toolsMenu->setPosition({76.f, 12.f});
                auto toolsItem = CCMenuItemExt::createSpriteExtra(
                    ButtonSprite::create("Tools", "goldFont.fnt", "GJ_button_01.png", .48f),
                    [](auto) {
                        auto popup = IndexToolsPopup::create();
                        if (popup) popup->show();
                    });
                toolsItem->setID("emi-index-tools");
                toolsMenu->addChild(toolsItem);
                m_mainLayer->addChild(toolsMenu);
            }
        }

        void beginEdit(bool takeSnapshot = true) {
            m_editMode = true;
            setTitle("Edit Indexes");
            m_editNames.clear();
            m_editURLs.clear();
            if (m_list) {
                m_mainLayer->removeChild(m_list, true);
                m_list = nullptr;
            }
            if (m_listBackground) {
                m_mainLayer->removeChild(m_listBackground, true);
                m_listBackground = nullptr;
            }
            auto scroll = ScrollLayer::create(CCSize{320.f, 170.f}, true, true);
            scroll->setPosition({180.f, 149.f});
            scroll->setID("emi-index-scroll-frame");
            scroll->m_contentLayer->setPosition({0.f, 111.f});
            scroll->m_contentLayer->setID("emi-index-scroll-content");
            scroll->m_contentLayer->setLayout(ColumnLayout::create()->setGap(8.f)->setAxisReverse(true));

            if (takeSnapshot) {
                m_editOriginal = sources;
                m_editOriginalSelected = selected;
            }
            for (size_t i = 0; i < sources.size(); ++i) {
                auto row = CCNode::create();
                row->setAnchorPoint({0.f, 0.f});
                row->setContentSize({320.f, 76.f});
                row->setID(fmt::format("emi-index-row-{}", i));
                auto number = CCLabelBMFont::create(fmt::format("#{}", i + 1).c_str(), "goldFont.fnt");
                number->setID(fmt::format("emi-index-number-{}", i));
                number->setScale(.4f);
                number->setAnchorPoint({0.f, .5f});
                number->setPosition({4.f, 65.f});
                row->addChild(number);

                auto name = TextInput::create(230.f, "Display name");
                name->setID(fmt::format("emi-index-name-{}", i));
                name->setLabel("Name:");
                name->getCaptionLabel()->setFont("goldFont.fnt");
                name->setMaxCharCount(64);
                name->setString(sources[i].name);
                name->setPosition({125.f, 47.f});
                row->addChild(name);

                auto api = TextInput::create(230.f, "https://index.example.com");
                api->setID(fmt::format("emi-index-api-{}", i));
                api->setLabel("API URL:");
                api->getCaptionLabel()->setFont("goldFont.fnt");
                api->setMaxCharCount(256);
                api->setCommonFilter(CommonFilter::Text);
                api->setString(sources[i].apiURL);
                api->setPosition({125.f, 12.f});
                row->addChild(api);
                m_editNames.push_back(name);
                m_editURLs.push_back(api);

                CCNode* deleteIcon = CCSprite::createWithSpriteFrameName("delete-button.png");
                if (!deleteIcon) deleteIcon = CCSprite::createWithSpriteFrameName("delete-button");
                if (!deleteIcon) deleteIcon = CCLabelBMFont::create("X", "bigFont.fnt");
                auto deleteButton = CCMenuItemExt::createSpriteExtra(deleteIcon, [this, i](auto) {
                    if (i >= sources.size()) return;
                    createQuickPopup(
                        "Delete Index",
                        fmt::format("Are you sure you want to delete \"{}\" from your index list?", sources[i].name),
                        "Cancel", "Delete",
                        [this, i](FLAlertLayer*, bool confirmed) {
                            if (!confirmed || i >= sources.size()) return;
                            for (size_t j = 0; j < sources.size(); ++j) {
                                if (j == i) continue;
                                if (j < m_editNames.size() && m_editNames[j]) {
                                    sources[j].name = trim(m_editNames[j]->getString());
                                    sources[j].apiURL = normalizeAPIBaseURL(m_editURLs[j]->getString());
                                }
                            }
                            auto selectedURL = selected >= 0 && selected < static_cast<int>(sources.size())
                                ? sources[selected].apiURL : std::string{};
                            sources.erase(sources.begin() + static_cast<int>(i));
                            if (sources.empty()) selected = 0;
                            else {
                                auto active = std::find_if(sources.begin(), sources.end(),
                                    [&](IndexSource const& source) { return source.apiURL == selectedURL; });
                                selected = active == sources.end()
                                    ? std::min(static_cast<int>(i), static_cast<int>(sources.size()) - 1)
                                    : static_cast<int>(std::distance(sources.begin(), active));
                            }
                            m_editNames.clear();
                            m_editURLs.clear();
                            if (m_list) {
                                m_mainLayer->removeChild(m_list, true);
                                m_list = nullptr;
                            }
                            beginEdit(false);
                        }
                    );
                });
                deleteButton->setID(fmt::format("emi-index-delete-{}", i));
                deleteButton->setScale(.55f);
                deleteButton->setPosition({290.f, 30.f});
                auto deleteMenu = CCMenu::create();
                deleteMenu->setAnchorPoint({0.f, 0.f});
                deleteMenu->setPosition({0.f, 0.f});
                deleteMenu->setContentSize({320.f, 76.f});
                deleteMenu->setID(fmt::format("emi-index-delete-menu-{}", i));
                deleteMenu->addChild(deleteButton);
                row->addChild(deleteMenu);

                scroll->m_contentLayer->addChild(row);
            }
            scroll->m_contentLayer->updateLayout();
            m_mainLayer->addChild(scroll);
            m_list = scroll;
            buildFooter();
        }

        void cancelEdit() {
            sources = m_editOriginal;
            selected = m_editOriginalSelected;
            m_editOriginal.clear();
            m_editMode = false;
            setTitle("Even More Indexes");
            m_editNames.clear();
            m_editURLs.clear();
            m_editOriginal.clear();
            rebuildList();
            buildFooter();
        }

        void saveEdits() {
            std::vector<IndexSource> updated = sources;
            std::unordered_set<std::string> seen;
            for (size_t i = 0; i < updated.size(); ++i) {
                auto name = trim(m_editNames[i]->getString());
                auto apiURL = normalizeAPIBaseURL(m_editURLs[i]->getString());
                auto key = apiURL;
                std::transform(key.begin(), key.end(), key.begin(),
                    [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (name.empty() || name.size() > 64 || apiURL.empty()) {
                    FLAlertLayer::create("Invalid Index",
                        fmt::format("Index #{} needs a name and a valid HTTPS API base URL.", i + 1), "OK")->show();
                    return;
                }
                if (!seen.insert(key).second) {
                    FLAlertLayer::create("Duplicate Index",
                        fmt::format("Index #{} uses an API endpoint that is already listed.", i + 1), "OK")->show();
                    return;
                }
                updated[i].name = name;
                updated[i].apiURL = apiURL;
            }
            sources = std::move(updated);
            save();
            m_editMode = false;
            m_editOriginal.clear();
            setTitle("Even More Indexes");
            m_editNames.clear();
            m_editURLs.clear();
            rebuildList();
            buildFooter();
        }

        void onClose(CCObject* sender) override {
            if (m_editMode) {
                sources = m_editOriginal;
                selected = m_editOriginalSelected;
                m_editOriginal.clear();
                m_editMode = false;
            }
            Popup::onClose(sender);
        }

        bool init() {
            if (!Popup::init(420.f, 280.f)) return false;
            setTitle("Even More Indexes");

            rebuildList();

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

    static void openManager() {
        ensureOpenGeodeIndexSource();
        IndexManagerPopup::create()->show();
    }

    static void applySelectedIndex(std::string& url) {
        constexpr std::string_view officialAPI = "https://api.geode-sdk.org";
        constexpr std::string_view openGeodeAPI = "https://open-geode.ir";
        std::string endpoint = std::string(officialAPI);
        if (enabled && selected >= 0 && selected < static_cast<int>(sources.size())) {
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
        if (enabled && selected >= 0 && selected < static_cast<int>(sources.size())) {
            return sources[selected].apiURL == "https://open-geode.ir";
        }
        return false;
    }

    static void applyUnverified(web::WebRequest& req, std::string& url) {
        constexpr std::string_view officialAPI = "https://api.geode-sdk.org";
        std::string activeAPI = std::string(officialAPI);
        if (enabled && selected >= 0 && selected < static_cast<int>(sources.size())) {
            activeAPI = sources[selected].apiURL;
        }
        if (!unverified || url.rfind(activeAPI, 0) != 0) return;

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
            if (auto reload = typeinfo_cast<CCMenuItem*>(parent->querySelector(
                "right-actions-menu > reload-button"
            ))) reload->activate();
        });

        auto toggle = CCMenuItemExt::createTogglerWithStandardSprites(.6f,
            [](CCMenuItemToggler* item) {
                emi::enabled = !emi::enabled;
                emi::save();
            });
        toggle->setID("emi-indexes-enabled-toggle");
        toggle->toggle(emi::enabled);
        toggle->setPosition({20.f, 45.f});
        m_buttonMenu->addChild(toggle);

        auto customLabel = CCLabelBMFont::create("Custom", "bigFont.fnt");
        customLabel->setID("emi-indexes-custom-label");
        customLabel->setScale(.4f);
        customLabel->setAnchorPoint({0.f, .5f});
        customLabel->setPosition({32.f, 45.f});
        m_buttonMenu->addChild(customLabel);

        auto settingsIcon = CCSprite::createWithSpriteFrameName("GJ_optionsBtn_001.png");
        auto settings = CCMenuItemExt::createSpriteExtra(
            settingsIcon,
            [](auto) { emi::openManager(); });
        settings->setID("emi-indexes-entry");
        settingsIcon->setScale(.32f);
        settings->m_scaleMultiplier = 1.32f;
        settings->setPosition({95.f, 45.f});
        m_buttonMenu->addChild(settings);

        auto unv = CCMenuItemExt::createTogglerWithStandardSprites(.6f,
            [](CCMenuItemToggler* item) {
                emi::unverified = !emi::unverified;
                emi::save();
            });
        unv->setID("emi-unverified-toggle");
        unv->toggle(emi::unverified);
        // Keep the unchecked sprite behind the checked sprite so the two
        // standard toggle states cannot visually cover one another.
        if (unv->m_offButton) unv->m_offButton->setZOrder(-1);
        if (unv->m_onButton) unv->m_onButton->setZOrder(1);
        unv->setPosition({20.f, 20.f});
        m_buttonMenu->addChild(unv);

        auto unvLabel = CCLabelBMFont::create("Unverified", "bigFont.fnt");
        unvLabel->setID("emi-unverified-label");
        unvLabel->setScale(.4f);
        unvLabel->setAnchorPoint({0.f, .5f});
        unvLabel->setPosition({32.f, 20.f});
        unvLabel->setID("emi-unverified-label");
        m_buttonMenu->addChild(unvLabel);

        emi::ensureOpenGeodeIndexSource();
        if (Loader::get()->isModLoaded("lil2kki.open-geode-index-2.2091")) {
            auto menu = Ref(m_buttonMenu);
            auto removeLegacyControls = [menu] {
                if (!menu) return;
                std::function<void(CCNode*)> visit = [&](CCNode* parent) {
                    if (!parent) return;
                    std::vector<CCNode*> remove;
                    for (auto node : CCArrayExt<CCNode*>(parent->getChildren())) {
                        if (!node) continue;
                        auto pos = node->getPosition();
                        auto label = typeinfo_cast<CCLabelBMFont*>(node);
                        bool legacyLabel = label && std::string(label->getString()) == "Alt. Index";
                        bool legacyToggle = typeinfo_cast<CCMenuItemToggler*>(node) &&
                            node->getID() != "emi-indexes-enabled-toggle" &&
                            std::abs(pos.x - 20.f) < 1.f && std::abs(pos.y - 45.f) < 1.f;
                        if (legacyLabel || legacyToggle) remove.push_back(node);
                        else visit(node);
                    }
                    for (auto node : remove) parent->removeChild(node, true);
                };
                visit(menu);
            };
            Loader::get()->queueInMainThread([removeLegacyControls] {
                removeLegacyControls();
                Loader::get()->queueInMainThread([removeLegacyControls] {
                    removeLegacyControls();
                    Loader::get()->queueInMainThread(removeLegacyControls);
                });
            });
        }
    }

    void show() {
        FLAlertLayer::show();
        if (!CCScene::get()->querySelector("ModsLayer")) return;
        if (typeinfo_cast<FiltersPopup*>(this)) setupForFiltersPopup();
        if (typeinfo_cast<ModPopup*>(this)) setupForModPopup();
    }
};

$on_mod(Loaded) {
    emi::load();
    web::WebRequestInterceptEvent().listen(
        [](std::string_view, web::WebRequest& req) {
            std::string url = req.getUrl().data();
            if (url.find("emi-internal-check=1") != std::string::npos) {
                return ListenerResult::Propagate;
            }
            if (url.size() >= 11 && url.compare(url.size() - 11, 11, "/favicon.ico") == 0) {
                return ListenerResult::Propagate;
            }
            if (url.rfind("https://api.geode-sdk.org", 0) == 0) {
                req.header("X-Upstream-Url", url);
            }
            emi::applySelectedIndex(url);
            emi::applyUnverified(req, url);
            req.url(url);
            return ListenerResult::Propagate;
        },
        Priority::VeryLate
    ).leak();
}
