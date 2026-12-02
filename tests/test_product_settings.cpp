// Settings/navigation/storage tests: synthetic data only, no GPU or network.
#include <array>
#include <fstream>
#include <sstream>
#include <string>

#include "../src/product/settings.h"
#include "product_test_util.h"

using namespace om;

static void decoderTests() {
    TerminalKeyDecoder d;
    d.feed(27, 0);
    CHECK(d.poll(20) == 0);
    d.feed('[', 21);
    d.feed('A', 22);
    CHECK(d.poll(22) == kKeyUp);
    CHECK(d.poll(200) == 0);
    d.feed(27, 300);
    CHECK(d.poll(399) == 0);
    CHECK(d.poll(400) == 27);
    uint64_t now = 500;
    for (const auto &pair : {std::make_pair("\x1b[D", kKeyLeft), {"\x1b[C", kKeyRight}, {"\x1b[Z", kKeyBackTab},
                             {"\x1bOQ", kKeyF2}, {"\x1b[12~", kKeyF2}, {"\x1b[5~", kKeyPageUp}, {"\x1b[6~", kKeyPageDown}}) {
        for (const char c : std::string(pair.first)) d.feed(static_cast<unsigned char>(c), ++now);
        CHECK(d.poll(++now) == pair.second);
    }
    for (const unsigned char c : std::string("\x1b[99~")) d.feed(c, ++now);
    CHECK(d.poll(++now) == 0);
    d.feed(27, ++now);
    d.feed('q', ++now);
    CHECK(d.poll(++now) == 0);
    d.feed('q', ++now);
    CHECK(d.poll(++now) == 'q');
    d.feed('2', ++now);
    d.feed(0, ++now);
    d.feed('0', ++now);
    CHECK(d.poll(++now) == '2');
    CHECK(d.poll(++now) == kKeyNonAscii);
    CHECK(d.poll(++now) == '0');
    CHECK(d.poll(++now) == 0);

    const TerminalSize oldSize{100, 30};
    const TerminalSize newSize{80, 24};
    const auto checkInput = [](const ConsoleInputKey &input, int key, uint64_t marker, TerminalSize size) {
        CHECK(input.key == key);
        CHECK(input.screenMarker == marker);
        CHECK(input.size.columns == size.columns && input.size.rows == size.rows);
    };
    TerminalKeyDecoder contextual;
    contextual.feed(27, 0, 10, oldSize);
    CHECK(contextual.pollWithContext(50).key == 0);
    CHECK(contextual.pollWithContext(99).key == 0);
    checkInput(contextual.pollWithContext(100), 27, 10, oldSize);
    contextual.feed(27, 110, 10, oldSize);
    contextual.feed('q', 210, 20, newSize);
    checkInput(contextual.pollWithContext(210), 27, 10, oldSize);
    checkInput(contextual.pollWithContext(210), 'q', 20, newSize);
    contextual.feed(27, 250, 10, oldSize);
    contextual.feed('[', 255, 10, oldSize);
    CHECK(contextual.pollWithContext(270).key == 0);
    contextual.feed('B', 275, 20, newSize);
    contextual.feed('x', 275, 20, newSize);
    checkInput(contextual.pollWithContext(276), kKeyDown, 10, oldSize);
    checkInput(contextual.pollWithContext(276), 'x', 20, newSize);
    CHECK(contextual.pollWithContext(277).key == 0);
#if defined(_WIN32)
    const auto key = [](WORD code, wchar_t character, DWORD modifiers = 0, BOOL down = TRUE) {
        KEY_EVENT_RECORD event{};
        event.bKeyDown = down;
        event.wVirtualKeyCode = code;
        event.uChar.UnicodeChar = character;
        event.dwControlKeyState = modifiers;
        return dash_detail::windowsConsoleKey(event);
    };
    CHECK(key(VK_TAB, L'\t') == '\t');
    CHECK(key(VK_TAB, L'\t', SHIFT_PRESSED) == kKeyBackTab);
    CHECK(key(VK_UP, 0, SHIFT_PRESSED) == kKeyUp);
    CHECK(key(VK_UP, 0, LEFT_ALT_PRESSED) == 0);
    CHECK(key(VK_PRIOR, 0, LEFT_CTRL_PRESSED) == 0);
    CHECK(key(VK_F2, 0) == kKeyF2);
    CHECK(key(VK_F2, 0, SHIFT_PRESSED) == 0);
    CHECK(key('Q', L'q', 0, FALSE) == 0);
    CHECK(key('C', 3, LEFT_CTRL_PRESSED) == 3);
    CHECK(key('Q', L'@', RIGHT_ALT_PRESSED | LEFT_CTRL_PRESSED) == '@');
    CHECK(key(0, L'\u00e0') == kKeyNonAscii);
    CHECK(key(0, L'\uff21') == kKeyNonAscii);
#endif
}

static void savedMeterBillTests() {
    using namespace std::chrono_literals;
    CHECK(meter_archive::validPathText(u8"季度 q.cmr"));
    CHECK(!meter_archive::validPathText(std::string("a\0b.cmr", 7)));
    CHECK(!meter_archive::validPathText("a\xc2\x9b" "b.cmr"));
    CHECK(!meter_archive::validPathText("a\xc2"));
    CHECK(meter_archive::validReport(std::string(70000, '0')));
    CHECK(!meter_archive::validReport(std::string(256 * 1024, '0')));
    CHECK(!meter_archive::validReport("line\x1b[2J"));
    std::atomic<bool> entered{false}, release{false}, exited{false};
    std::atomic<int> calls{0};
    SettingsPanel settings;
    settings.open({});
    settings.group = 2;
    settings.field = 5;
    settings.groupsFocused = false;
    auto &page = settings.meterArchive;
    page.read = [&](const meter_archive::Selection &selection, const std::atomic<bool> &) {
        ++calls;
        if (selection.current == "first.cmr" && selection.previous == "prior q.cmr") {
            entered.store(true);
            const auto deadline = std::chrono::steady_clock::now() + 3s;
            while (!release.load() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(1ms);
            exited.store(true);
            return std::string("PRIVATE FIRST\n");
        }
        return selection.current == "second q.cmr" && selection.previous.empty()
            ? std::string("PRIVATE SECOND\n") : std::string{};
    };
    const auto waitFor = [&](const auto &condition) {
        const auto deadline = std::chrono::steady_clock::now() + 3s;
        do {
            page.poll();
            if (condition()) return true;
            std::this_thread::sleep_for(1ms);
        } while (std::chrono::steady_clock::now() < deadline);
        return false;
    };
    settings.key('\r', {});
    CHECK(page.visible && calls.load() == 0);
    page.openSelected("first.cmr", "prior q.cmr");
    const auto selected = page.render(80, 24, ColorLevel::None);
    CHECK(selected.find("Verify both archives") != std::string::npos && calls.load() == 0);
    CHECK(selected.find("first.cmr") == std::string::npos && selected.find("prior q.cmr") == std::string::npos);
    settings.key('\r', {});
    CHECK(waitFor([&] { return entered.load(); }));
    settings.key(27, {});
    CHECK(!page.visible && !exited.load());
    settings.open({});
    CHECK(!exited.load()); // Reopening the root must not join the still-running cancelled reader.
    page.open();
    page.key('\r');
    for (char c : std::string("second q.cmr")) CHECK(!page.key(c));
    page.key('\r');
    CHECK(calls.load() == 1 && page.render(80, 24, ColorLevel::None).find("Previous read stopping") != std::string::npos);
    release.store(true);
    CHECK(waitFor([&] {
        page.key('\r');
        return calls.load() == 2;
    }));
    CHECK(waitFor([&] { return page.render(80, 24, ColorLevel::None).find("Verified report ready") != std::string::npos; }));
    CHECK(page.render(80, 24, ColorLevel::None).find("PRIVATE") == std::string::npos);
    page.key('i');
    const auto verified = page.render(80, 24, ColorLevel::None);
    CHECK(verified.find("PRIVATE SECOND") != std::string::npos && verified.find("PRIVATE FIRST") == std::string::npos);
    page.key('o');
    page.key('q');
    page.key(200);
    page.key('\r');
    CHECK(calls.load() == 2 && page.render(80, 24, ColorLevel::None).find("Invalid path") != std::string::npos);
    CHECK(page.key(3) && !page.visible);
}

static void panelTests() {
    SettingsPanel p;
    p.open(UiPreferences{});
    CHECK(!p.dirty());
    int saved = 0;
    auto ok = [&](const UiPreferences &, std::string *) { ++saved; return true; };
    p.key('\t', ok);
    p.key(' ', ok);
    CHECK(p.dirty() && p.active.refreshMs == 500 && p.draft.refreshMs == 1000);
    CHECK(saved == 0);
    CHECK(p.changes().size() == 1);
    p.key(kKeyF2, ok);
    CHECK(p.page == SettingsPage::Review);
    p.key(27, ok);
    CHECK(p.page == SettingsPage::Browse && saved == 0);
    p.key('v', ok);
    p.key('\r', [](const UiPreferences &, std::string *error) { *error = "synthetic write failure"; return false; });
    CHECK(p.active.refreshMs == 500 && p.dirty());
    CHECK(p.message == "synthetic write failure");
    p.key(kKeyF2, ok);
    CHECK(saved == 1 && !p.dirty() && p.active.refreshMs == 1000);
    p.key(kKeyDown, ok);
    p.key(' ', ok);
    CHECK(p.draft.color == false && p.active.color == true);
    p.key(27, ok);
    CHECK(p.page == SettingsPage::Leave);
    p.key(27, ok);
    CHECK(p.page == SettingsPage::Browse && p.dirty());
    p.key(27, ok);
    CHECK(p.key('d', ok) == SettingsResult::Close && !p.visible && !p.dirty());
    p.open(UiPreferences{});
    p.key(kKeyRight, ok);
    p.key('\t', ok);
    CHECK(p.key(' ', ok) == SettingsResult::OpenRuntime);
    CHECK(!p.dirty());
    CHECK(p.key('q', ok) == SettingsResult::Quit);
    CHECK(p.key(3, ok) == SettingsResult::Quit);
    p.open(UiPreferences{});
    p.group = 8;
    p.groupsFocused = false;
    p.key(' ', ok);
    CHECK(p.draft.hideWorker && !p.active.hideWorker);
    const std::string frame = p.render(100, 24, ColorLevel::None);
    CHECK(frame.find("Privacy") != std::string::npos && frame.find("Hide worker") != std::string::npos);
    for (int width : {20, 40, 80, 120}) {
        const auto text = p.render(width, 24, ColorLevel::None);
        CHECK(std::count(text.begin(), text.end(), '\n') < 24);
        size_t from = 0;
        for (size_t end = text.find('\n'); end != std::string::npos; end = text.find('\n', from)) {
            CHECK(end - from < static_cast<size_t>(width));
            from = end + 1;
        }
    }
    p.group = 0;
    p.field = 2;
    for (int width : {40, 80, 120}) {
        const auto text = p.render(width, 12, ColorLevel::None);
        CHECK(text.find("> Recent events") != std::string::npos);
        CHECK(std::count(text.begin(), text.end(), '\n') < 12);
    }
    DashModel model;
    model.worker = "synthetic-sensitive-label";
    model.events.push_back({"00:00:00", "synthetic event"});
    DashView view;
    view.columns = 120;
    view.hideWorker = true;
    view.showEvents = false;
    const auto dashboard = renderDashboard(model, view);
    CHECK(dashboard.find(model.worker) == std::string::npos);
    CHECK(dashboard.find("synthetic event") == std::string::npos);
    CHECK(dashboard.find("[S] Settings") != std::string::npos);
    const std::string donationLink = "https://github.com/CaseYwY/CanaryMiner#developer-donation";
    CHECK(dashboard.find(donationLink) == std::string::npos);
    p.open(UiPreferences{});
    p.group = 0;
    p.groupsFocused = false;
    p.field = 3;
    CHECK(p.render(20, 12, ColorLevel::None).find("> Donation link [ ]") != std::string::npos);
    p.key(' ', ok);
    CHECK(p.render(20, 12, ColorLevel::None).find("> Donation link [x]") != std::string::npos);
    CHECK(!p.active.showDonationLink && p.draft.showDonationLink);
    CHECK(p.changes() == std::vector<std::string>{"Show donation link: off -> on"});
    p.key('v', ok);
    CHECK(p.render(20, 12, ColorLevel::None).find("off -> on") != std::string::npos);
    p.key('\r', ok);
    model.donationOn = false;
    view.options = p.active;
    view.columns = 60;
    CHECK(renderDashboard(model, view).find(donationLink) != std::string::npos);
    CHECK(renderDashboard(model, view).find("Donation (off)") != std::string::npos);
    CHECK(renderPlainSummary(model, 0).find(donationLink) == std::string::npos);
    p.open(UiPreferences{});
    p.group = 3;
    p.field = 0;
    p.groupsFocused = false;
    CHECK(p.key('\r', ok) == SettingsResult::OpenManualMarket);
    p.key(kKeyDown, ok);
    CHECK(p.key('\r', ok) == SettingsResult::None && p.marketReadiness.visible);
    CHECK(p.render(60,12,ColorLevel::None).find("HTTPS build off") != std::string::npos);
    p.marketReadiness.setContext(true, true);
    struct Feed { const char *pair, *role, *flag, *shortFlag; };
    const std::array<Feed,6> feeds = {{
        {"Gate PEARL_USDT", "Latest Pearl price", "--allow-public-trades", "Request + flag"},
        {"Kraken USDTUSD", "Latest USD FX", "--allow-public-tickers", "Request + flag"},
        {"MEXC PEARLUSDT", "1h Pearl closes", "--allow-public-hour-only", "Hour only / paired"},
        {"Coinbase USDT-USD", "1h USD FX closes", "--allow-public-hour-only", "Hour only / paired"},
        {"Kraken USDTUSD", "1h USD FX fallback", "--kraken-fallback", "Hour + fallback"},
        {"Pearl Blockbook", "Next block subsidy", "--allow-public-reward", "Request + flag"}
    }};
    for (size_t i = 0; i < feeds.size(); ++i) {
        const auto &feed = feeds[i];
        const auto wide = p.render(60,12,ColorLevel::None);
        CHECK(wide.find(feed.pair) != std::string::npos && wide.find(feed.role) != std::string::npos &&
              wide.find(feed.flag) != std::string::npos);
        const auto compact = p.render(20,12,ColorLevel::None);
        CHECK(compact.find("Public feeds " + std::to_string(i + 1) + "/6") != std::string::npos &&
              compact.find(feed.pair) != std::string::npos && compact.find(feed.role) != std::string::npos &&
              compact.find(feed.shortFlag) != std::string::npos &&
              compact.find("HTTPS build on") != std::string::npos &&
              compact.find("CLI: --no-market") != std::string::npos);
        for (const auto *frame : {&wide, &compact}) {
            std::istringstream lines(*frame);
            std::string row, last;
            int count = 0;
            while (std::getline(lines,row)) {
                CHECK(row.size() < (frame == &wide ? 60u : 20u));
                last = row;
                ++count;
            }
            CHECK(count <= 12 && last == "Tab/Arrows Esc Q");
        }
        p.key('\t', ok);
    }
    CHECK(p.render(60,12,ColorLevel::None).find("Public feeds 1/6") != std::string::npos);
    p.key(kKeyBackTab, ok);
    CHECK(p.render(60,12,ColorLevel::None).find("Next block subsidy") != std::string::npos);
    p.key(kKeyBackTab, ok);
    const auto fallback = p.render(60,12,ColorLevel::None);
    CHECK(fallback.find("Public feeds 5/6") != std::string::npos &&
          fallback.find("verified Coinbase gap") != std::string::npos &&
          fallback.find("provisional last row") != std::string::npos);
    CHECK(p.render(20,8,ColorLevel::None).find("[Esc] Back [Q] Stop") != std::string::npos);
    CHECK(p.key(3, ok) == SettingsResult::Quit);
    p.key(27, ok);
    CHECK(!p.marketReadiness.visible && p.field == 1 && !p.dirty());
    CHECK(p.key('\r', ok) == SettingsResult::None);
    CHECK(p.render(60,12,ColorLevel::None).find("Public feeds 1/6") != std::string::npos);
}

#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
static void nativeMarketReadinessContext() {
    using Key = i18n::MarketReadinessMessageKey;
    const auto label = [](Key key) { return i18n::marketReadinessMessage("zh-Hans", key).text; };
    CHECK(i18n::marketReadinessMessage("zh-Hans", Key::BuildOn).locale == "zh-Hans");
    const RuntimePreferences defaults;
    CHECK(!defaults.economicModeRequested && !defaults.publicTickersRequested &&
          !defaults.publicRewardRequested && !defaults.publicMarketCloudflareDoh);

    SettingsPanel panel;
    panel.open(UiPreferences{});
    panel.group = 3;
    panel.field = 1;
    panel.groupsFocused = false;
    LanguageSettingsContext presentation;
    presentation.nativeTerminal = true;
    presentation.requested.language = "zh-Hans";
    presentation.requested.textOrder = TerminalTextOrder::Logical;
    unsigned writes = 0;
    const auto save = [&](const UiPreferences &, std::string *) {
        ++writes;
        return false;
    };
    const auto key = [&](int code) {
        return panel.key(code, save, {}, {}, 0, {}, {}, {}, {}, {}, &presentation);
    };
    const auto frame = [&] { return panel.render(60, 12, ColorLevel::None, &presentation); };
    CHECK(frame().find(label(Key::Entry)) != std::string::npos);
    CHECK(key('\r') == SettingsResult::None && panel.marketReadiness.visible);

    panel.marketReadiness.setContext(true, false);
    const auto available = frame();
    CHECK(available.find("Gate PEARL_USDT") != std::string::npos);
    CHECK(available.find(label(Key::BuildOn)) != std::string::npos);
    CHECK(available.find("--no-market") == std::string::npos);
    CHECK(available.find(label(Key::Approval)) != std::string::npos);
    CHECK(available.find(label(Key::Credit)) != std::string::npos);

    panel.marketReadiness.setContext(true, true);
    const auto suppressed = frame();
    CHECK(suppressed.find(label(Key::BuildOn)) != std::string::npos);
    CHECK(suppressed.find("--no-market") != std::string::npos);
    CHECK(suppressed.find(label(Key::Approval)) != std::string::npos);
    key('v');
    key('\r');
    CHECK(panel.marketReadiness.visible && !panel.dirty() && !writes);

    presentation.requested.textOrder = TerminalTextOrder::Ascii;
    const auto english = frame();
    CHECK(english == panel.render(60, 12, ColorLevel::None));
    CHECK(english.find("HTTPS build on") != std::string::npos && english.find("CLI: --no-market") != std::string::npos);
    CHECK(key(27) == SettingsResult::None && !panel.marketReadiness.visible && panel.field == 1);
    CHECK(!panel.dirty() && !writes);
}
#endif

static void storeTests() {
    UiPreferences p;
    std::string error;
    CHECK(parseUiPreferences(uiPreferencesJson(p), &p, &error));
    CHECK(!p.showDonationLink && uiPreferencesJson(p).find("show_donation_link") == std::string::npos);
    const auto before = p;
    for (const std::string invalid : {"{}", "[]", "{\"schema_version\":3}", "{\"schema_version\":1,\"refresh_ms\":1}",
                                      "{\"schema_version\":1,\"hide_worker\":1}", "{\"schema_version\":1,\"unknown\":true}",
                                      "{\"schema_version\":1,\"schema_version\":1}", "{\"schema_version\":1,\"show_donation_link\":true}",
                                      "{\"schema_version\":2,\"show_donation_link\":1}"}) {
        CHECK(!parseUiPreferences(invalid, &p, &error));
        CHECK(p == before);
    }
    CHECK(parseUiPreferences("{\"schema_version\":2,\"show_donation_link\":true}", &p, &error) && p.showDonationLink);
    const auto dir = std::filesystem::path(makeScratchDir("ui-preferences"));
    const auto path = dir / "preferences.json";
    UiPreferencesStore store(path);
    CHECK(!store.save(p, &error));
    CHECK(store.load(&p, &error));
    CHECK(!std::filesystem::exists(path));
    p.hideWorker = true;
    CHECK(store.save(p, &error));
    UiPreferencesStore second(path);
    UiPreferences loaded;
    CHECK(second.load(&loaded, &error) && loaded == p);
    p.refreshMs = 250;
    CHECK(store.save(p, &error));
    CHECK(!second.save(loaded, &error));
    CHECK(error.find("externally") != std::string::npos);
    CHECK(second.load(&loaded, &error) && loaded == p);
    auto lockPath = path;
    lockPath += ".lock";
    CHECK(std::filesystem::create_directory(lockPath));
    CHECK(!second.save(loaded, &error));
    CHECK(std::filesystem::remove(lockPath));
    CHECK(second.save(loaded, &error));
    CHECK(second.save(loaded, &error));  // replacement must work on Windows too
    { std::ofstream file(path); file << std::string(16385, 'x'); }
    CHECK(!second.load(&loaded, &error));
    CHECK(std::filesystem::remove(path));
    { std::ofstream file(path); file << "{\"schema_version\":1,\"hide_worker\":true}"; }
    UiPreferencesStore legacy(path);
    CHECK(legacy.load(&loaded, &error) && loaded.hideWorker && loaded.detailsEnabled && loaded.logEnabled && !loaded.showDonationLink);
    auto backup = path;
    backup += ".v1.bak";
    { std::ofstream file(backup); file << "invalid synthetic rollback"; }
    CHECK(!legacy.save(loaded, &error));
    CHECK(legacy.load(&loaded, &error) && loaded.hideWorker);
    CHECK(std::filesystem::remove(backup));
    CHECK(legacy.save(loaded, &error));
    CHECK(std::filesystem::exists(backup));
    CHECK(std::filesystem::remove(backup));
    CHECK(std::filesystem::remove(path));
    CHECK(std::filesystem::remove(dir));
}

template<class Store,class Value,class Open>
static void diagnosticOpenCase(const std::filesystem::path &path,const std::string &missing,const std::string &prefix,const Open &open){
    SettingsPanel panel;panel.open(UiPreferences{});open(&panel,static_cast<Store *>(nullptr));
    CHECK(panel.message==missing&&panel.visible&&!panel.dirty());
    const std::string bytes="{invalid synthetic diagnostic input";
    {std::ofstream file(path);file<<bytes;}
    Store store(path);Value value;std::string error;CHECK(!store.load(&value,&error));
    open(&panel,&store);CHECK(panel.message==prefix+error&&panel.active==UiPreferences{}&&panel.draft==UiPreferences{});
    CHECK(!panel.runtime.visible&&!panel.game.visible&&!panel.poolSecurity.visible&&!panel.language.visible&&!panel.manual.visible&&!panel.electricity.visible&&!panel.tariff.visible);
    std::ifstream input(path);const std::string retained((std::istreambuf_iterator<char>(input)),std::istreambuf_iterator<char>());input.close();
    CHECK(retained==bytes);CHECK(std::filesystem::remove(path));
}
static void diagnosticOpenTests(){
    const auto dir=std::filesystem::path(makeScratchDir("root-diagnostic-open"));const auto path=dir/"synthetic.json";
    diagnosticOpenCase<RuntimePreferencesStore,RuntimePreferences>(path,"Runtime controls unavailable: no local defaults target configured.","Runtime controls unavailable: ",[](SettingsPanel *p,RuntimePreferencesStore *s){openRuntimeControls(p,s,{});});
    diagnosticOpenCase<ManualMarketStore,ManualMarketPreferences>(path,"Offline-market settings unavailable: no local target configured.","Offline-market settings unavailable: ",[](SettingsPanel *p,ManualMarketStore *s){openManualMarketControls(p,s,{});});
    diagnosticOpenCase<GamePreferencesStore,GamePreferences>(path,"Game defaults unavailable: no local target.","Game defaults unavailable: ",[](SettingsPanel *p,GamePreferencesStore *s){openGameControls(p,s,{});});
    diagnosticOpenCase<PoolSecurityPreferencesStore,PoolSecurityPreferences>(path,"Pool security declarations unavailable: no local target.","Pool security declarations unavailable: ",[](SettingsPanel *p,PoolSecurityPreferencesStore *s){openPoolSecurityControls(p,s,{});});
    diagnosticOpenCase<LanguagePreferencesStore,LanguagePreferences>(path,"Language requests unavailable: no local target.","Language requests unavailable: ",[](SettingsPanel *p,LanguagePreferencesStore *s){openLanguageControls(p,s,{});});
    diagnosticOpenCase<ElectricityPreferencesStore,ElectricityPreferences>(path,"Electricity settings unavailable: no local target.","Electricity settings unavailable: ",[](SettingsPanel *p,ElectricityPreferencesStore *s){openElectricityControls(p,s,{});});
    diagnosticOpenCase<TariffDeclarationStore,JsonValue>(path,"Combined tariff settings unavailable: no local target.","Combined tariff unavailable: ",[](SettingsPanel *p,TariffDeclarationStore *s){openTariffControls(p,s);});
    CHECK(std::filesystem::is_empty(dir)&&std::filesystem::remove(dir));
}

int main() {
    decoderTests();
    savedMeterBillTests();
    panelTests();
#if defined(CANARY_NATIVE_SETTINGS_LANGUAGE)
    nativeMarketReadinessContext();
#endif
    storeTests();
    diagnosticOpenTests();
    return finishTests("product_settings");
}
