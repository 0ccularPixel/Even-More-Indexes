#include <Geode/Geode.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/LazySprite.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/ui/Style.hpp>
#include <Geode/utils/ColorProvider.hpp>
#include <Geode/ui/ScrollLayer.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/modify/FLAlertLayer.hpp>

#include <algorithm>
#include <cctype>
#include <functional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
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

    class SourceEditorPopup : public GeodePopup {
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
            if (!GeodePopup::init(350.f, 260.f)) return false;
            m_editIndex = editIndex;
            m_onSaved = std::move(onSaved);
            bool editing = editIndex >= 0 && editIndex < static_cast<int>(sources.size());
            setTitle(editing ? "Edit Index" : "Add Index");
            auto center = m_mainLayer->getContentWidth() / 2.f;

            m_name = TextInput::create(270.f, "Display name");
            m_name->setLabel("Name:");
            m_name->setMaxCharCount(64);
            m_name->setPosition({center, 174.f});
            m_mainLayer->addChild(m_name);

            m_repo = TextInput::create(270.f, "https://index.example.com");
            m_repo->setLabel("API URL:");
            m_repo->setCommonFilter(CommonFilter::Text);
            m_repo->setMaxCharCount(256);
            m_repo->setPosition({center, 112.f});
            m_mainLayer->addChild(m_repo);

            m_priority = TextInput::create(90.f, "1");
            m_priority->setLabel("Priority:");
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
                createGeodeButton("Cancel", false, GeodeButtonSprite::Default),
                [this](auto) { onClose(nullptr); }
            );
            auto saveBtn = CCMenuItemExt::createSpriteExtra(
                createGeodeButton("Save", true, GeodeButtonSprite::Install),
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
            priority = std::clamp(priority, 1, static_cast<int>(sources.size()) + (m_editIndex < 0 ? 1 : 0));

            if (m_editIndex >= 0 && m_editIndex < static_cast<int>(sources.size())) {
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


    static bool initFullscreenIndexLayer(CCLayer* layer, CCNode*& content, float designWidth, float designHeight, char const* title) {
        if (!layer || !layer->CCLayer::init()) return false;
        auto win = CCDirector::sharedDirector()->getWinSize();
        // EMI screens are hosted in their own pushed scene, not drawn over
        // the Geode ModsLayer / current gameplay scene.
        auto background = CCLayerColor::create(ccc4(18, 23, 30, 255), win.width, win.height);
        background->setPosition({0.f, 0.f});
        layer->addChild(background, -10);
        auto scale = std::min((win.width - 24.f) / designWidth, (win.height - 24.f) / designHeight);
        scale = std::clamp(scale, .5f, 1.f);
        auto root = CCNode::create();
        root->setContentSize({designWidth, designHeight});
        root->setPosition({win.width / 2.f, win.height / 2.f});
        root->setScale(scale);
        layer->addChild(root);
        auto panel = CCLayerColor::create(ccc4(22, 29, 38, 255), designWidth, designHeight);
        root->addChild(panel, -1);
        auto topRule = CCLayerColor::create(ccc4(61, 91, 105, 255), designWidth, 2.f);
        topRule->setPosition({0.f, designHeight - 2.f});
        root->addChild(topRule, 1);
        auto heading = CCLabelBMFont::create(title, "bigFont.fnt");
        heading->setScale(.62f);
        heading->setAnchorPoint({0.f, .5f});
        heading->setPosition({20.f, designHeight - 25.f});
        root->addChild(heading, 2);
        content = root;
        return true;
    }

    class IndexManagerLayer;

    class BrowseIndexesLayer : public CCLayer {
        CCNode* m_mainLayer = nullptr;
        std::function<void()> m_onReturn;

        struct FeaturedIndex {
            char const* name;
            char const* url;
            char const* description;
            char const* category;
            char const* logoURL;
        };

        static void loadLogo(std::string url, CCNode* row, CCLabelBMFont* fallback) {
            if (url.empty() || !row || !fallback) return;
            auto logo = LazySprite::create({48.f, 48.f}, false);
            if (!logo) return;
            logo->setAutoResize(true);
            logo->setPosition({40.f, 52.f});
            Ref<CCLabelBMFont> fallbackRef = fallback;
            logo->setLoadCallback([logo, fallbackRef](Result<> result) {
                if (result && fallbackRef) {
                    if (auto parent = fallbackRef->getParent()) parent->removeChild(fallbackRef, true);
                }
            });
            row->addChild(logo, 3);
            logo->loadFromUrl(url);
        }

        bool init(std::function<void()> onReturn) {
            m_onReturn = std::move(onReturn);
            if (!initFullscreenIndexLayer(this, m_mainLayer, 430.f, 390.f, "Browse Indexes")) return false;

            auto intro = CCLabelBMFont::create(
                "Discover community indexes and subscribe to them", "bigFont.fnt");
            intro->setScale(.38f);
            intro->setOpacity(210);
            intro->setPosition({215.f, 340.f});
            m_mainLayer->addChild(intro);

            auto section = CCLabelBMFont::create("FEATURED INDEXES", "goldFont.fnt");
            section->setScale(.42f);
            section->setAnchorPoint({0.f, .5f});
            section->setPosition({22.f, 307.f});
            m_mainLayer->addChild(section);

            auto list = ScrollLayer::create(CCSize{394.f, 220.f}, true, true);
            list->setPosition({215.f, 150.f});
            list->setID("emi-browse-scroll-frame");
            list->m_contentLayer->setPosition({0.f, 0.f});
            list->m_contentLayer->setID("emi-browse-scroll-content");
            list->m_contentLayer->setLayout(ColumnLayout::create()->setGap(8.f)->setAxisReverse(true));

            static FeaturedIndex const featured[] = {
                {
                    "Open Geode Index",
                    "https://open-geode.ir",
                    "The community-maintained index for discovering Geode mods.",
                    "COMMUNITY INDEX",
                    "https://open-geode.ir/favicon.ico"
                },
                {
                    "EMI Example Index",
                    "https://emi-index.0ccularpixel.workers.dev",
                    "A test index showcasing OccularPixel mods and API compatibility.",
                    "TEST INDEX",
                    "https://emi-index.0ccularpixel.workers.dev/favicon.ico"
                }
            };

            std::vector<std::pair<Ref<CCNode>, std::string>> searchableRows;
            for (auto const& entry : featured) {
                auto row = CCNode::create();
                row->setAnchorPoint({0.f, 0.f});
                row->setContentSize({394.f, 104.f});
                row->setID(fmt::format("emi-browse-entry-{}", entry.name));

                auto panel = CCLayerColor::create(ColorProvider::get()->color("mod-developer-item-bg"_spr), 394.f, 104.f);
                panel->setPosition({0.f, 0.f});
                row->addChild(panel);

                auto fallback = CCLabelBMFont::create("n/a", "bigFont.fnt");
                fallback->setScale(.43f);
                fallback->setOpacity(128);
                fallback->setPosition({40.f, 52.f});
                fallback->setID("emi-browse-logo-fallback");
                row->addChild(fallback, 2);
                loadLogo(entry.logoURL, row, fallback);

                auto category = CCLabelBMFont::create(entry.category, "goldFont.fnt");
                category->setScale(.31f);
                category->setAnchorPoint({0.f, .5f});
                category->setOpacity(205);
                category->setPosition({84.f, 83.f});
                row->addChild(category);

                auto name = CCLabelBMFont::create(entry.name, "bigFont.fnt");
                name->setScale(.48f);
                name->setAnchorPoint({0.f, .5f});
                name->setPosition({84.f, 63.f});
                row->addChild(name);

                auto descriptionText = std::string(entry.description);
                if (descriptionText.size() > 68) descriptionText = descriptionText.substr(0, 65) + "...";
                auto description = CCLabelBMFont::create(descriptionText.c_str(), "bigFont.fnt");
                description->setScale(.34f);
                description->setAnchorPoint({0.f, .5f});
                description->setOpacity(215);
                description->setPosition({84.f, 42.f});
                row->addChild(description);

                auto endpoint = CCLabelBMFont::create(entry.url, "chatFont.fnt");
                endpoint->setScale(.28f);
                endpoint->setAnchorPoint({0.f, .5f});
                endpoint->setOpacity(145);
                endpoint->setPosition({84.f, 20.f});
                row->addChild(endpoint);

                bool subscribed = sourceAlreadyExists(entry.url);
                auto actionSprite = createGeodeButton(
                    subscribed ? "Added" : "Subscribe", false,
                    subscribed ? GeodeButtonSprite::Gray : GeodeButtonSprite::Install);
                if (subscribed) actionSprite->setColor({170, 190, 170});
                auto action = CCMenuItemExt::createSpriteExtra(actionSprite, [this, entry](auto) {
                    if (sourceAlreadyExists(entry.url)) {
                        FLAlertLayer::create("Already Added",
                            "This index is already in your Indexes list.", "OK")->show();
                        return;
                    }
                    if (sources.size() >= MAX_SOURCES) {
                        FLAlertLayer::create("Index Limit",
                            "You can add up to 32 indexes. Remove one before adding another.", "OK")->show();
                        return;
                    }
                    sources.push_back({entry.name, entry.url, false});
                    if (sources.size() == 1) selected = 0;
                    save();
                    auto returnToManager = m_onReturn;
                    onClose(nullptr);
                    if (returnToManager) returnToManager();
                });
                action->setEnabled(!subscribed);
                action->setPosition({340.f, 52.f});
                auto menu = CCMenu::create();
                menu->setPosition({0.f, 0.f});
                menu->setContentSize({394.f, 104.f});
                menu->addChild(action);
                row->addChild(menu, 4);
                std::string searchable = std::string(entry.name) + " " + entry.description + " " + entry.category + " " + entry.url;
                std::transform(searchable.begin(), searchable.end(), searchable.begin(),
                    [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                searchableRows.emplace_back(Ref<CCNode>(row), std::move(searchable));
                list->m_contentLayer->addChild(row);
            }

            auto search = TextInput::create(310.f, "Search indexes...");
            search->setID("emi-browse-search");
            search->setMaxCharCount(64);
            search->setCommonFilter(CommonFilter::Text);
            search->setPosition({215.f, 275.f});
            search->setCallback([searchableRows, content = Ref<CCNode>(list->m_contentLayer)](std::string const& value) mutable {
                auto query = value;
                std::transform(query.begin(), query.end(), query.begin(),
                    [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                for (auto const& [row, searchable] : searchableRows) {
                    if (row) row->setVisible(query.empty() || searchable.find(query) != std::string::npos);
                }
                if (content) content->updateLayout();
            });
            m_mainLayer->addChild(search);

            list->m_contentLayer->updateLayout();
            m_mainLayer->addChild(list);
            auto browseBorders = createGeodeListBorders({394.f, 220.f});
            browseBorders->setPosition({215.f, 150.f});
            m_mainLayer->addChild(browseBorders, 10);

            auto close = CCMenuItemExt::createSpriteExtra(
                createGeodeButton("Back", false, GeodeButtonSprite::Default),
                [this](auto) {
                    auto returnToManager = m_onReturn;
                    onClose(nullptr);
                    if (returnToManager) returnToManager();
                });
            auto footer = CCMenu::create();
            footer->setPosition({215.f, 22.f});
            footer->addChild(close);
            m_mainLayer->addChild(footer);
            return true;
        }

    public:
        void show() {
            auto scene = CCScene::create();
            scene->setID("emi-index-manager-scene");
            scene->addChild(this);
            CCDirector::sharedDirector()->pushScene(scene);
        }
        void onClose(CCObject*) {
            if (auto director = CCDirector::sharedDirector()) director->popScene();
        }
        static BrowseIndexesLayer* create(std::function<void()> onReturn) {
            auto ret = new BrowseIndexesLayer();
            if (ret && ret->init(std::move(onReturn))) { ret->autorelease(); return ret; }
            delete ret;
            return nullptr;
        }
    };

    class IndexManagerLayer : public CCLayer {
        CCNode* m_mainLayer = nullptr;
        ScrollLayer* m_list = nullptr;
        CCMenu* m_footer = nullptr;

        void rebuildList() {
            if (m_list) {
                m_mainLayer->removeChild(m_list, true);
                m_list = nullptr;
            }
            auto list = ScrollLayer::create(CCSize{380.f, 232.f}, true, true);
            list->setPosition({210.f, 169.f});
            list->setID("emi-index-scroll-frame");
            list->m_contentLayer->setPosition({0.f, -63.f});
            list->m_contentLayer->setID("emi-index-scroll-content");
            list->m_contentLayer->setLayout(ScrollLayer::createDefaultListLayout(7.f));

            for (size_t i = 0; i < sources.size(); ++i) {
                auto row = CCNode::create();
                row->setAnchorPoint({0.f, 0.f});
                row->setContentSize({380.f, 46.f});
                row->setID(fmt::format("emi-index-row-{}", i));
                auto rowPanel = CCLayerColor::create(ColorProvider::get()->color("mod-list-bg"_spr), 380.f, 46.f);
                rowPanel->setPosition({0.f, 0.f});
                row->addChild(rowPanel, -1);
                auto controls = CCMenu::create();
                controls->setAnchorPoint({0.f, 0.f});
                controls->setPosition({0.f, 0.f});
                controls->setContentSize({380.f, 46.f});
                controls->setID(fmt::format("emi-index-row-controls-{}", i));
                row->addChild(controls);

                auto check = CCMenuItemExt::createTogglerWithStandardSprites(.55f,
                    [this, i](CCMenuItemToggler*) {
                        if (i >= sources.size()) return;
                        selected = static_cast<int>(i);
                        save();
                        rebuildList();
                    });
                check->toggle(static_cast<int>(i) == selected);
                check->setPosition({15.f, 23.f});
                controls->addChild(check);

                auto displayName = sources[i].name;
                if (displayName.size() > 23) displayName = displayName.substr(0, 20) + "...";
                auto label = CCLabelBMFont::create(displayName.c_str(), "bigFont.fnt");
                label->setID(fmt::format("emi-index-name-{}", i));
                label->setScale(.42f);
                label->setAnchorPoint({0.f, .5f});
                label->setPosition({34.f, 30.f});
                if (static_cast<int>(i) == selected) label->setColor({160, 220, 255});
                row->addChild(label);

                auto endpointText = sources[i].apiURL;
                if (endpointText.size() > 46) endpointText = endpointText.substr(0, 43) + "...";
                auto endpointLabel = CCLabelBMFont::create(endpointText.c_str(), "chatFont.fnt");
                endpointLabel->setScale(.25f);
                endpointLabel->setAnchorPoint({0.f, .5f});
                endpointLabel->setOpacity(150);
                endpointLabel->setPosition({34.f, 11.f});
                row->addChild(endpointLabel);

                auto pinIcon = CCSprite::createWithSpriteFrameName("geode.loader/pin.png");
                if (pinIcon) {
                    pinIcon->setColor(sources[i].pinned ? ccYELLOW : ccWHITE);
                    pinIcon->setOpacity(sources[i].pinned ? 255 : 175);
                }
                auto pin = CCMenuItemExt::createSpriteExtra(pinIcon, [this, i](auto) {
                    if (i >= sources.size()) return;
                    auto source = sources[i];
                    auto selectedURL = selected >= 0 && selected < static_cast<int>(sources.size())
                        ? sources[selected].apiURL : std::string{};
                    if (!source.pinned) {
                        source.unpinnedPosition = static_cast<int>(i);
                        source.pinned = true;
                        sources.erase(sources.begin() + static_cast<int>(i));
                        auto insertAt = std::find_if(sources.begin(), sources.end(),
                            [](IndexSource const& item) { return !item.pinned; });
                        sources.insert(insertAt, source);
                    } else {
                        source.pinned = false;
                        sources.erase(sources.begin() + static_cast<int>(i));
                        auto firstUnpinned = std::find_if(sources.begin(), sources.end(),
                            [](IndexSource const& item) { return !item.pinned; });
                        auto pinnedCount = static_cast<int>(std::distance(sources.begin(), firstUnpinned));
                        auto insertAt = std::clamp(source.unpinnedPosition, pinnedCount, static_cast<int>(sources.size()));
                        sources.insert(sources.begin() + insertAt, source);
                    }
                    auto active = std::find_if(sources.begin(), sources.end(),
                        [&](IndexSource const& item) { return item.apiURL == selectedURL; });
                    selected = active == sources.end() ? 0 : static_cast<int>(std::distance(sources.begin(), active));
                    save();
                    rebuildList();
                });
                pin->setID(fmt::format("emi-index-pin-{}", i));
                pin->setScale(.43f);
                pin->setPosition({238.f, 23.f});
                controls->addChild(pin);

                auto upIcon = CCSprite::createWithSpriteFrameName("GJ_arrow_02_001.png");
                if (upIcon) upIcon->setRotation(90.f);
                auto up = CCMenuItemExt::createSpriteExtra(upIcon, [this, i](auto) {
                    if (i == 0 || i >= sources.size() || sources[i].pinned != sources[i - 1].pinned) return;
                    std::swap(sources[i], sources[i - 1]);
                    if (selected == static_cast<int>(i)) --selected;
                    else if (selected == static_cast<int>(i - 1)) ++selected;
                    save();
                    rebuildList();
                });
                up->setID(fmt::format("emi-index-up-{}", i));
                up->setScale(.34f);
                up->setEnabled(i > 0 && sources[i].pinned == sources[i - 1].pinned);
                up->setPosition({260.f, 23.f});
                controls->addChild(up);

                auto downIcon = CCSprite::createWithSpriteFrameName("GJ_arrow_02_001.png");
                if (downIcon) downIcon->setRotation(-90.f);
                auto down = CCMenuItemExt::createSpriteExtra(downIcon, [this, i](auto) {
                    if (i + 1 >= sources.size() || sources[i].pinned != sources[i + 1].pinned) return;
                    std::swap(sources[i], sources[i + 1]);
                    if (selected == static_cast<int>(i)) ++selected;
                    else if (selected == static_cast<int>(i + 1)) --selected;
                    save();
                    rebuildList();
                });
                down->setID(fmt::format("emi-index-down-{}", i));
                down->setScale(.34f);
                down->setEnabled(i + 1 < sources.size() && sources[i].pinned == sources[i + 1].pinned);
                down->setPosition({280.f, 23.f});
                controls->addChild(down);

                auto editSprite = createGeodeButton("Edit", false, GeodeButtonSprite::Default);
                auto edit = CCMenuItemExt::createSpriteExtra(editSprite, [this, i](auto) {
                    if (i >= sources.size()) return;
                    auto popup = SourceEditorPopup::create(static_cast<int>(i), [] { IndexManagerLayer::create()->show(); });
                    if (popup) { onClose(nullptr); popup->show(); }
                });
                edit->setID(fmt::format("emi-index-edit-{}", i));
                edit->setPosition({315.f, 23.f});
                controls->addChild(edit);

                auto deleteDisplay = createGeodeButton("Delete", false, GeodeButtonSprite::Delete);
                auto remove = CCMenuItemExt::createSpriteExtra(deleteDisplay, [this, i](auto) {
                    if (i >= sources.size()) return;
                    createQuickPopup("Delete Index",
                        fmt::format("Are you sure you want to remove \"{}\" from your Indexes list?", sources[i].name),
                        "Cancel", "Delete",
                        [this, i](FLAlertLayer*, bool confirmed) {
                            if (!confirmed || i >= sources.size()) return;
                            auto selectedURL = selected >= 0 && selected < static_cast<int>(sources.size())
                                ? sources[selected].apiURL : std::string{};
                            sources.erase(sources.begin() + static_cast<int>(i));
                            if (sources.empty()) selected = 0;
                            else {
                                auto active = std::find_if(sources.begin(), sources.end(),
                                    [&](IndexSource const& item) { return item.apiURL == selectedURL; });
                                selected = active == sources.end()
                                    ? std::min(static_cast<int>(i), static_cast<int>(sources.size()) - 1)
                                    : static_cast<int>(std::distance(sources.begin(), active));
                            }
                            save();
                            rebuildList();
                        });
                });
                remove->setID(fmt::format("emi-index-delete-{}", i));
                remove->setPosition({355.f, 23.f});
                controls->addChild(remove);
                list->m_contentLayer->addChild(row);
            }
            list->m_contentLayer->updateLayout();
            m_mainLayer->addChild(list);
            auto managerBorders = createGeodeListBorders({380.f, 232.f});
            managerBorders->setPosition({210.f, 169.f});
            m_mainLayer->addChild(managerBorders, 10);
            m_list = list;
        }

        void buildFooter() {
            auto footer = CCMenu::create();
            footer->setID("emi-index-manager-footer");
            footer->setPosition({210.f, 25.f});
            footer->setLayout(RowLayout::create()->setGap(12.f));
            footer->addChild(CCMenuItemExt::createSpriteExtra(
                createGeodeButton("Close", false, GeodeButtonSprite::Default),
                [this](auto) { onClose(nullptr); }));
            footer->addChild(CCMenuItemExt::createSpriteExtra(
                createGeodeButton("Browse", false, GeodeButtonSprite::Default),
                [this](auto) { onClose(nullptr); BrowseIndexesLayer::create([] { IndexManagerLayer::create()->show(); })->show(); }));
            footer->updateLayout();
            m_mainLayer->addChild(footer);
            m_footer = footer;

            auto addIcon = CCSprite::createWithSpriteFrameName("geode.loader/add-mod-button.png");
            if (!addIcon) addIcon = CCSprite::createWithSpriteFrameName("add-mod-button.png");
            CCMenuItemSpriteExtra* add = nullptr;
            if (addIcon) {
                addIcon->setScale(.72f);
                add = CCMenuItemExt::createSpriteExtra(addIcon, [this](auto) {
                    auto popup = SourceEditorPopup::create(-1, [] { IndexManagerLayer::create()->show(); });
                    if (popup) { onClose(nullptr); popup->show(); }
                });
            } else {
                add = CCMenuItemExt::createSpriteExtra(
                    ButtonSprite::create("+", "goldFont.fnt", "GJ_button_01.png", .5f),
                    [this](auto) {
                        auto popup = SourceEditorPopup::create(-1, [] { IndexManagerLayer::create()->show(); });
                        if (popup) { onClose(nullptr); popup->show(); }
                    });
                add->setScale(.72f);
            }
            add->setID("emi-index-manual-add");
            add->setPosition({395.f, 315.f});
            auto corner = CCMenu::create();
            corner->setPosition({0.f, 0.f});
            corner->addChild(add);
            m_mainLayer->addChild(corner);
        }

        bool init() {
            if (!initFullscreenIndexLayer(this, m_mainLayer, 420.f, 340.f, "Indexes")) return false;
            rebuildList();
            buildFooter();
            return true;
        }
    public:
        void show() {
            auto scene = CCScene::create();
            scene->setID("emi-index-browse-scene");
            scene->addChild(this);
            CCDirector::sharedDirector()->pushScene(scene);
        }
        void onClose(CCObject*) {
            if (auto director = CCDirector::sharedDirector()) director->popScene();
        }
        static IndexManagerLayer* create() {
            auto ret = new IndexManagerLayer();
            if (ret && ret->init()) { ret->autorelease(); return ret; }
            delete ret;
            return nullptr;
        }
    };

    static void openManager() {
        ensureOpenGeodeIndexSource();
        IndexManagerLayer::create()->show();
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

        auto manager = CCMenuItemExt::createSpriteExtra(
            ButtonSprite::create("Indexes", "bigFont.fnt", "GJ_button_01.png", .5f),
            [](auto) { emi::openManager(); });
        manager->setID("emi-indexes-entry");
        manager->setPosition({53.f, 45.f});
        m_buttonMenu->addChild(manager);

        auto unv = CCMenuItemExt::createTogglerWithStandardSprites(.6f,
            [](CCMenuItemToggler* item) {
                emi::unverified = !emi::unverified;
                emi::save();
            });
        unv->setID("emi-unverified-toggle");
        unv->toggle(emi::unverified);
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
            // Catalogue logos are external image assets, not Geode API calls.
            // Do not route the Open Geode favicon through the selected index.
            if (url == "https://open-geode.ir/favicon.ico") {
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
