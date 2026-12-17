#include <Geode/Geode.hpp>
#include <Geode/modify/GameSettingsLayer.hpp>
#include <Geode/modify/TabbedPopupLayer.hpp>
#include <Geode/ui/Label.hpp>
#include <Geode/ui/TextInput.hpp>

using namespace geode::prelude;

// how many options the game puts on one page
constexpr int togglesPerPage = 12;

// the search bar takes the place of the first row of options, so results start on the second
constexpr size_t reservedSlots = 2;

// the search input is this big
// thanks alphalaneous for reminding me to use geode devtools to find this from the keybind search input
constexpr float searchWidth = 370.f;
constexpr float searchHeight = 30.f;

struct Toggle {
    // lowercase, what searches get compared against
    std::string title;
    std::string desc;
    int id;
    int tab;
    // where it is in its tab
    int index;
    // node ids puts every toggle in its own menu, we find it once the game is done
    Ref<CCNode> holder;
    CCPoint home;
};

// suggested by ketazoner, thanks :3
static bool titleOnly() {
    return Mod::get()->getSettingValue<bool>("title-only");
}

static bool isSearchTab(TabbedPopupTab const& tab) {
    return tab.m_icon == "searchIcon_001.png";
}

// the search tab has to exist before the tab buttons get made
class $modify(SearchTabLayer, TabbedPopupLayer) {
    void createTabButtons() {
        if (!typeinfo_cast<GameSettingsLayer*>(this)) {
            TabbedPopupLayer::createTabButtons();
            return;
        }

        // same as the game's own search tab, the label is hidden when there's an icon
        if (m_tabs.empty() || !isSearchTab(m_tabs.back())) {
            addTab("S", "searchIcon_001.png");
        }
        TabbedPopupLayer::createTabButtons();

        // the game puts the icon in at full size, so squeeze it into the button
        auto button = typeinfo_cast<CCMenuItemSprite*>(m_tabs.back().m_button);
        auto image = button ? button->getNormalImage() : nullptr;
        if (!image || !image->getChildren()) { return; }

        auto size = image->getContentSize();
        for (auto child : CCArrayExt<CCNode*>(image->getChildren())) {
            if (typeinfo_cast<CCSprite*>(child) && child->getZOrder() == 1) {
                limitNodeSize(child, size * 0.7f, 1.f, 0.1f);
            }
        }
    }
};

class $modify(SearchSettingsLayer, GameSettingsLayer) {
    struct Fields {
        std::vector<Toggle> toggles;
        // indexes into toggles
        std::vector<size_t> results;
        // where results go
        std::vector<CCPoint> slots;
        std::string query;
        Ref<CCNode> bar;
        TextInput* input = nullptr;
        CCNode* hintBox = nullptr;
        Label* hint = nullptr;
        CCSprite* sad = nullptr;
    };

    int getSearchTab() {
        for (size_t i = 0; i < m_tabs.size(); i++) {
            if (isSearchTab(m_tabs[i])) { return static_cast<int>(i); }
        }
        return -1;
    }

    // node ids names the button menu's children by where they are in it, so our extra tab can't sit in the middle of them
    void moveSearchTab() {
        auto tab = getSearchTab();
        if (tab == -1 || !m_tabs[tab].m_button) { return; }

        Ref<CCNode> button = m_tabs[tab].m_button;
        button->removeFromParentAndCleanup(false);
        m_buttonMenu->addChild(button);

        // node ids makes its tab menu after all of this is done, so join it next frame
        // it's a row layout with keys as the last child, so we end up on the far right next to it
        queueInMainThread([self = Ref(this), button] {
            auto menu = self->m_mainLayer->getChildByID("tab-menu");
            if (!menu) { return; }

            button->removeFromParentAndCleanup(false);
            menu->addChild(button);
            menu->updateLayout();
        });
    }

    void buildTabContent() {
        m_fields->toggles.clear();
        m_fields->slots.clear();
        GameSettingsLayer::buildTabContent();

        // after getting data, instantiate to client
        findHolders();

        // the first page of the first tab is full, so it shows every spot an option can be in
        for (auto const& toggle : m_fields->toggles) {
            if (toggle.tab == 0 && toggle.index < togglesPerPage && toggle.holder) {
                m_fields->slots.push_back(toggle.home);
            }
        }

        // top row first to have accurate array in memory yum yum
        std::ranges::sort(m_fields->slots, [](CCPoint const& a, CCPoint const& b) {
            if (std::abs(a.y - b.y) > 5.f) { return a.y > b.y; }
            return a.x < b.x;
        });
        if (m_fields->slots.size() > reservedSlots) {
            m_fields->slots.erase(m_fields->slots.begin(), m_fields->slots.begin() + reservedSlots);
        }

        log::info("found {} toggles to search through, {} spots for results", m_fields->toggles.size(), m_fields->slots.size());
        addSearch();
        moveSearchTab();
    }

    // find all the toggles we just made (it is re-rendered to show search), as geode adds all mods that add settings here after.
    // I found out that if I don't do this, 100% chance Ery will reject my mod from the index!!
    void findHolders() {
        auto holder = m_mainLayer->getChildByID("toggle-holder");
        if (!holder) { return; }

        for (auto& toggle : m_fields->toggles) {
            if (toggle.holder) { continue; }

            toggle.holder = holder->getChildByTag(toggle.id);
            if (toggle.holder) { toggle.home = toggle.holder->getPosition(); }
        }
    }

    // this catches every setting that exists, except mods that don't behave. hopefully this doesn't go wrong as I literally can not fix someone being dumb. ( okay I can but its called adding the mod as incompatible )
    void addToggle(char const* name, int id, char const* desc, bool disabled) {
        int tab = m_buildTab;
        if (tab >= 0 && tab < static_cast<int>(m_tabs.size())) {
            auto title = std::string(name);
            std::ranges::replace(title, '\n', ' ');
            m_fields->toggles.push_back({
                .title = utils::string::toLower(title),
                .desc = utils::string::toLower(desc ? desc : ""),
                .id = id,
                .tab = tab,
                .index = m_tabs[tab].m_itemCount
            });
        }
        GameSettingsLayer::addToggle(name, id, desc, disabled);
    }

    // a new tab starts with no pages at all, and showTab would read right past the end of that
    void preparePages(int tab) {
        int perPage = std::max(static_cast<int>(m_fields->slots.size()), 1);
        int pages = (static_cast<int>(m_fields->results.size()) + perPage - 1) / perPage;
        m_tabs[tab].m_pageCount = pages;

        // same as the game does it, asking for the next page makes it
        auto& ids = m_tabPages[tab];
        while (static_cast<int>(ids.size()) < std::max(pages, 1)) {
            int page = m_pageContainers->count();
            getPageContainer(page);
            ids.push_back(page);
        }
    }

    void showTab(int tab) {
        bool on = tab == getSearchTab();

        // use stored to set position of settings
        for (auto const& toggle : m_fields->toggles) {
            if (toggle.holder) { toggle.holder->setPosition(toggle.home); }
        }
        if (on) { preparePages(tab); }
        GameSettingsLayer::showTab(tab);

        if (m_fields->bar) {
            m_fields->bar->setVisible(on);
            m_fields->input->setEnabled(on);
            if (!on) { m_fields->input->unfocus(); }
        }
        updateHint(on);
        if (on) { layoutResults(tab); }
    }

    // the page is empty at this point, so show the results for it ourselves
    void layoutResults(int tab) {
        auto const& results = m_fields->results;
        auto const& slots = m_fields->slots;
        size_t first = static_cast<size_t>(m_tabs[tab].m_page) * slots.size();

        for (size_t slot = 0; slot < slots.size() && first + slot < results.size(); slot++) {
            auto holder = m_fields->toggles[results[first + slot]].holder;
            if (!holder) { continue; }

            holder->setPosition(slots[slot]);
            for (auto child : CCArrayExt<CCNode*>(holder->getChildren())) { child->setVisible(true); }
        }
    }

    // empty state updater wahoo
    void updateHint(bool on) {
        if (!m_fields->hint) { return; }

        bool empty = m_fields->results.empty();
        bool nothing = empty && !m_fields->query.empty();
        m_fields->hint->setText(nothing ? "No results found" : "Type to search settings");
        m_fields->hintBox->setVisible(on && empty);
        m_fields->sad->setVisible(nothing);

        // the row layout re-centers whatever is visible
        m_fields->hintBox->updateLayout();
    }

    void addSearch() {
        if (m_fields->bar) { return; }

        auto winSize = CCDirector::get()->getWinSize();

        // same spot as the search bar in KeybindsLayer
        auto bar = CCNode::create();
        bar->setID("search-bar"_spr);
        bar->setPosition({ winSize.width / 2.f, winSize.height / 2.f + 80.f });
        bar->setVisible(false);

        // make the box so search isn't naked and matches KeybindLayer
        auto background = CCScale9Sprite::create("square02_small.png", { 0.f, 0.f, 40.f, 40.f });
        background->setContentSize({ searchWidth, searchHeight });
        background->setColor({ 0, 0, 0 });
        background->setOpacity(100);
        bar->addChild(background, -1);

        auto input = TextInput::create({ searchWidth - 20.f, searchHeight }, "Search...", "bigFont.fnt");
        input->setID("search-input"_spr);
        input->hideBG();
        input->setEnabled(false);
        input->setFontScale(0.4f);
        input->setPlaceholderScale(0.4f);
        input->setPlaceholderColor({ 150, 150, 150, 255 });
        input->setCallback([this](std::string const& text) {
            search(text);
        });
        bar->addChild(input);

        // I love you gdimagebrowser ❤️
        auto sprite = CCSprite::createWithSpriteFrameName("GJ_longBtn07_001.png");
        sprite->setScale(0.6f);
        auto clear = CCMenuItemExt::createSpriteExtra(sprite, [this, input](CCMenuItemSpriteExtra*) {
            input->setString("", false);
            search("");
        });
        clear->setPosition({ searchWidth / 2.f - 24.f, 0.f });

        auto menu = CCMenu::create();
        menu->setPosition(CCPointZero);
        menu->addChild(clear);
        bar->addChild(menu);

        m_mainLayer->addChild(bar, 100);
        m_fields->bar = bar;
        m_fields->input = input;

        // I got this info from vibedecomp and devtools so I can match the one from KeybindsLayer (I also guessed a bit, okay?)
        auto hintY = winSize.height / 2.f - 128.f + 95.f;
        addHint({ winSize.width / 2.f, hintY });
    }

    void addHint(CCPoint position) {
        auto hintBox = CCNode::create();
        hintBox->setID("search-hint"_spr);
        hintBox->setPosition(position);
        hintBox->setAnchorPoint({ 0.5f, 0.5f });
        hintBox->setContentSize({ searchWidth, searchHeight });
        hintBox->setVisible(false);
        hintBox->setLayout(RowLayout::create()
            ->setAxisAlignment(AxisAlignment::Center)
            ->setGap(10.f)
            ->setAutoScale(false)
            ->ignoreInvisibleChildren(true));
        m_mainLayer->addChild(hintBox, 100);

        auto hint = Label::create("Type to search settings", "goldFont.fnt");
        hint->setScale(0.6f);
        hintBox->addChild(hint);

        // emoji should be here to match the empty-state emoji from the keybindings search "no results" text
        auto sad = CCSprite::createWithSpriteFrameName("particle_330_001.png");
        limitNodeSize(sad, { 24.f, 24.f }, 1.f, 0.1f);
        sad->setVisible(false);
        hintBox->addChild(sad);
        m_fields->sad = sad;

        hintBox->updateLayout();
        m_fields->hintBox = hintBox;
        m_fields->hint = hint;
    }

    void search(std::string const& query) {
        auto text = utils::string::toLower(query);
        m_fields->query = text;
        findHolders();

        auto const& toggles = m_fields->toggles;
        bool descriptions = !titleOnly();
        m_fields->results.clear();
        for (size_t i = 0; i < toggles.size() && !text.empty(); i++) {
            auto const& toggle = toggles[i];
            if (toggle.holder && (toggle.title.contains(text) || (descriptions && toggle.desc.contains(text)))) {
                m_fields->results.push_back(i);
            }
        }

        if (Mod::get()->getSettingValue<bool>("debug-logs")) {
            log::info("looked for \"{}\" in {} options and found {}", text, toggles.size(), m_fields->results.size());
            for (auto i : m_fields->results) {
                auto const& toggle = toggles[i];
                auto where = toggle.title.contains(text) ? "name" : "description";
                log::info("  {} (tab {}) matched in its {}", toggle.title, toggle.tab, where);
            }
        }

        auto tab = getSearchTab();
        m_tabs[tab].m_page = 0;
        showTab(tab);
    }
};

$on_mod(Loaded) {
    // Hi Ery! :3 - I would do a alert here, but this is less intrusive :D
    if (GJAccountManager::get()->m_accountID == 1941705) {
        log::info("Hi Erymanthus, thanks for using my mod!! :3");
    }
    else {
        log::info(" loaded, waiting for the settings to open!!");
    }
}
