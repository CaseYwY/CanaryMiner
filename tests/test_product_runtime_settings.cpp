// Runtime defaults and contextual native editing. Synthetic files/clocks only; no mining/network.
#include <fstream>
#include <iterator>
#include "../src/product/settings.h"
#include "product_test_util.h"
#include "product/activation_messages.h"

using namespace om;

static void panelTests() {
    RuntimeSettingsPanel panel;
    RuntimeContext context;
    context.running = true;
    context.cliWorkWait = 0;  // presence matters: explicit zero overrides a stored positive wait
    context.cliNoHistory = true;
    context.effective.historyEnabled = false;
    panel.open({}, context);
    unsigned saves = 0;
    auto save = [&](const RuntimePreferences &, std::string *) { ++saves; return true; };
    panel.key('\r', save);
    CHECK(panel.page == RuntimeSettingsPage::EditWait);
    CHECK(panel.key('q', save) == RuntimeSettingsResult::None && panel.visible && panel.input == "q");
    panel.key('\r', save);
    CHECK(panel.page == RuntimeSettingsPage::EditWait && !panel.message.empty() && !panel.dirty());
    panel.key(27, save);
    panel.key('\r', save);
    for (char ch : std::string("345")) panel.key(ch, save);
    panel.key('\r', save);
    CHECK(panel.draft.workWaitMs == 345 && panel.active.workWaitMs == 0 && panel.dirty());
    panel.key('\t', save);
    panel.key(' ', save);
    CHECK(!panel.draft.historyEnabled && panel.active.historyEnabled);
    const auto configured = panel.render(120, 30, ColorLevel::None);
    CHECK(configured.find("CLI override") != std::string::npos);
    CHECK(configured.find("Next start with same flags: wait 0 ms; history off") != std::string::npos);
    CHECK(configured.find("Current host wait: 0 ms") != std::string::npos);
    panel.key('v', save);
    CHECK(panel.page == RuntimeSettingsPage::Review && saves == 0);
    const auto review = panel.render(120, 30, ColorLevel::None);
    CHECK(review.find("Host wait: 0 -> 345 ms") != std::string::npos && review.find("No deletion") != std::string::npos);
    panel.key('\r', [](const RuntimePreferences &, std::string *error) { *error = "synthetic failure"; return false; });
    CHECK(panel.dirty() && panel.message == "synthetic failure" && saves == 0);
    panel.key('\r', save);
    CHECK(!panel.dirty() && saves == 1 && panel.active.workWaitMs == 345);
    CHECK(panel.context.effective.workWaitMs == 0 && !panel.context.effective.historyEnabled);
    panel.key(' ', save);
    panel.key(27, save);
    CHECK(panel.page == RuntimeSettingsPage::Leave);
    panel.key(27, save);
    CHECK(panel.page == RuntimeSettingsPage::Browse && panel.dirty());
    panel.key(27, save);
    CHECK(panel.key('d', save) == RuntimeSettingsResult::Close && !panel.dirty() && !panel.visible);
    panel.open({}, {});
    panel.key('\r', save);
    CHECK(panel.key(3, save) == RuntimeSettingsResult::Quit);
    panel.open({}, {});
    panel.field = 1;
    for (int width : {20, 40, 80, 120}) for (int rows : {12, 16, 24}) {
        const auto text = panel.render(width, rows, ColorLevel::None);
        CHECK(text.find(width < 50 || rows < 20 ? "> History:" : "> Configured history") != std::string::npos);
        CHECK(std::count(text.begin(), text.end(), '\n') < rows);
        size_t begin = 0;
        for (size_t end = text.find('\n'); end != std::string::npos; end = text.find('\n', begin)) {
            CHECK(end - begin < static_cast<size_t>(width));
            begin = end + 1;
        }
    }
    CHECK(std::string(activationName(ChangeActivation::SeparatePermission)).find("permission") != std::string::npos);
    const std::array<ChangeActivation,5> phases={{ChangeActivation::Presentation,ChangeActivation::WorkBoundary,ChangeActivation::NextStart,ChangeActivation::SeparatePermission,static_cast<ChangeActivation>(999)}};
    const std::array<std::string,5> descriptions={{"live presentation","safe work boundary","next explicit start; no automatic restart","separate permission required","unsupported"}};
    std::array<const char *,5> pointers{};const auto original=runtimePreferencesJson(panel.active);
    for(std::size_t i=0;i<phases.size();++i){pointers[i]=activationName(phases[i]);CHECK(std::string(pointers[i])==descriptions[i]);}
    for(const auto &pack:i18n::activationLocalePacks())(void)i18n::activationMessage(pack.id,i18n::ActivationMessageKey::WorkBoundary);
    for(std::size_t i=0;i<phases.size();++i)CHECK(std::string(pointers[i])==descriptions[i]);
    CHECK(std::string(activationName(static_cast<ChangeActivation>(-1)))=="unsupported");
    CHECK(runtimePreferencesJson(panel.active)==original);
    panel.field = 2;
    CHECK(panel.render(20,12,ColorLevel::None).find("> Economy req [off]") != std::string::npos);
    panel.key(' ', save);
    CHECK(panel.draft.economicModeRequested && !panel.active.economicModeRequested);
    const auto compactBrowse = panel.render(20,12,ColorLevel::None);
    CHECK(compactBrowse.find("> Economy req [on]") != std::string::npos &&
          compactBrowse.find("Economy inactive") != std::string::npos);
    panel.key('v', save);
    const auto compactReview = panel.render(20,12,ColorLevel::None);
    CHECK(compactReview.find("Econ req off -> on") != std::string::npos &&
          compactReview.find("Economy inactive") != std::string::npos);
    const auto request = panel.render(100,24,ColorLevel::None);
    CHECK(request.find("Economic mode request: off -> on") != std::string::npos);
    CHECK(request.find("Economic mode is inactive") != std::string::npos);
    CHECK(request.find("next explicit start") == std::string::npos);
    CHECK(request.find("selected GPUs") == std::string::npos);
    panel.key('\r', save);
    CHECK(panel.active.economicModeRequested && !panel.context.effective.economicModeRequested);
    CHECK(panel.message == "Request saved. Economic mode is inactive.");
}

static void storeTests(const std::filesystem::path &directory) {
    RuntimePreferences value;
    std::string error;
    CHECK(parseRuntimePreferences(runtimePreferencesJson(value), &value, &error));
    CHECK(parseRuntimePreferences("{\"schema_version\":1}", &value, &error) && value.workWaitMs == 0 && value.historyEnabled &&
          !value.economicModeRequested && !value.publicTickersRequested && value.marketRefresh == MarketRefresh{} &&
          value.economicMarketTiming == EconomicMarketTiming{} && !value.publicMarketCloudflareDoh &&
          !value.publicRewardRequested && value.rewardRefreshSeconds == 300 && value.rewardMaxObservationAgeSeconds == 120);
    CHECK(value.marketRefresh.maxAttempts == 3 && value.marketRefresh.maxObservationAgeSeconds == 120);
    for (const std::string key : {"public_market_max_observation_age_seconds", "public_reward_max_observation_age_seconds"}) {
        const auto prefix = "{\"schema_version\":1,\"" + key + "\":";
        const bool reward = key == "public_reward_max_observation_age_seconds";
        for (unsigned age : {1u, 120u, 86400u}) {
            CHECK(parseRuntimePreferences(prefix + std::to_string(age) + "}", &value, &error));
            CHECK(value.marketRefresh.maxObservationAgeSeconds == (reward ? 120 : age));
            CHECK(value.rewardMaxObservationAgeSeconds == (reward ? age : 120));
            CHECK(!value.publicRewardRequested && !value.economicModeRequested);
            const auto saved = runtimePreferencesJson(value);
            CHECK((saved.find(key) != std::string::npos) == (age != 120));
            RuntimePreferences restored;
            CHECK(parseRuntimePreferences(saved, &restored, &error) && restored == value);
        }
        const auto prior = value;
        for (const auto invalid : {"0", "86401", "-1", "1.5", "true", "\"120\"", "null", "18446744073709551615"})
            CHECK(!parseRuntimePreferences(prefix + invalid + "}", &value, &error) && value == prior);
        CHECK(!parseRuntimePreferences(prefix + "1,\"" + key + "\":120}", &value, &error) && value == prior);
    }
    for (unsigned attempts = 1; attempts <= 5; ++attempts) {
        const auto json = "{\"schema_version\":1,\"public_market_max_attempts\":" + std::to_string(attempts) + "}";
        CHECK(parseRuntimePreferences(json, &value, &error) && value.marketRefresh.maxAttempts == attempts);
        const auto saved = runtimePreferencesJson(value);
        CHECK((saved.find("public_market_max_attempts") != std::string::npos) == (attempts != 3));
        RuntimePreferences restored;
        CHECK(parseRuntimePreferences(saved, &restored, &error) && restored == value);
    }
    for (const auto &text : {"{}", "[]", "{\"schema_version\":2}", "{\"schema_version\":1,\"work_wait_ms\":1001}",
            "{\"schema_version\":1,\"work_wait_ms\":-1}", "{\"schema_version\":1,\"work_wait_ms\":1.5}",
            "{\"schema_version\":1,\"history_enabled\":1}", "{\"schema_version\":1,\"schema_version\":1}",
            "{\"schema_version\":1,\"economic_mode_requested\":1}",
            "{\"schema_version\":1,\"public_tickers_requested\":\"on\"}",
            "{\"schema_version\":1,\"public_tickers_requested\":true,\"public_tickers_requested\":false}",
            "{\"schema_version\":1,\"public_reward_requested\":1}",
            "{\"schema_version\":1,\"public_reward_requested\":\"true\"}",
            "{\"schema_version\":1,\"public_reward_requested\":true,\"public_reward_requested\":false}",
            "{\"schema_version\":1,\"public_reward_refresh_seconds\":59}",
            "{\"schema_version\":1,\"public_reward_refresh_seconds\":86401}",
            "{\"schema_version\":1,\"public_reward_refresh_seconds\":60.5}",
            "{\"schema_version\":1,\"public_reward_refresh_seconds\":\"60\"}",
            "{\"schema_version\":1,\"public_reward_refresh_seconds\":true}",
            "{\"schema_version\":1,\"public_reward_refresh_seconds\":60,\"public_reward_refresh_seconds\":61}",
            "{\"schema_version\":1,\"public_market_cloudflare_doh\":\"cloudflare-doh\"}",
            "{\"schema_version\":1,\"public_market_cloudflare_doh\":true,\"public_market_cloudflare_doh\":false}",
            "{\"schema_version\":1,\"public_quote_refresh_seconds\":0}",
            "{\"schema_version\":1,\"public_quote_refresh_seconds\":1.5}",
            "{\"schema_version\":1,\"public_hour_refresh_seconds\":true}",
            "{\"schema_version\":1,\"public_hour_refresh_seconds\":86401}",
            "{\"schema_version\":1,\"public_hour_refresh_seconds\":18446744073709551615}",
            "{\"schema_version\":1,\"public_market_max_attempts\":0}",
            "{\"schema_version\":1,\"public_market_max_attempts\":6}",
            "{\"schema_version\":1,\"public_market_max_attempts\":-1}",
            "{\"schema_version\":1,\"public_market_max_attempts\":2.5}",
            "{\"schema_version\":1,\"public_market_max_attempts\":true}",
            "{\"schema_version\":1,\"public_market_max_attempts\":\"3\"}",
            "{\"schema_version\":1,\"public_market_max_attempts\":null}",
            "{\"schema_version\":1,\"public_market_max_attempts\":18446744073709551615}",
            "{\"schema_version\":1,\"public_market_max_attempts\":1,\"public_market_max_attempts\":5}",
            "{\"schema_version\":1,\"economic_market_refresh_seconds\":59}",
            "{\"schema_version\":1,\"economic_market_refresh_seconds\":86401}",
            "{\"schema_version\":1,\"economic_market_lookback_minutes\":0}",
            "{\"schema_version\":1,\"economic_market_lookback_minutes\":720}",
            "{\"schema_version\":1,\"economic_market_lookback_minutes\":1.5}",
            "{\"schema_version\":1,\"economic_market_lookback_minutes\":true}",
            "{\"schema_version\":1,\"unknown\":true}"}) {
        const auto prior = value;
        CHECK(!parseRuntimePreferences(text, &value, &error));
        CHECK(value == prior);
    }
    CHECK(!parseRuntimePreferences("{\"synthetic-confidential-key\":1,\"synthetic-confidential-key\":2}", &value, &error));
    CHECK(error.find("synthetic-confidential-key") == std::string::npos);
    RuntimeContext overrides;
    overrides.cliWorkWait = 0;
    overrides.cliNoHistory = true;
    value.workWaitMs = 500;
    auto effective = effectiveRuntimePreferences(value, overrides);
    CHECK(effective.workWaitMs == 0 && !effective.historyEnabled && value.workWaitMs == 500 && value.historyEnabled);
    const auto path = directory / std::filesystem::u8path(u8"合成-runtime.json");
    RuntimePreferencesStore store(path);
    CHECK(!store.save(value, &error));
    CHECK(store.load(&value, &error) && !std::filesystem::exists(path));
    CHECK(!value.economicModeRequested);
    value.workWaitMs = 345;
    value.historyEnabled = false;
    value.economicModeRequested = true;
    value.publicTickersRequested = true;
    value.publicMarketCloudflareDoh = true;
    value.publicRewardRequested = true;
    value.rewardRefreshSeconds = 86400;
    value.marketRefresh = {1, 86400, 5};
    value.economicMarketTiming = {60, 719};
    const auto legacyPath = directory / "read-only-v1-runtime.json";
    const std::string legacy = R"({
  "history_enabled":false, "work_wait_ms":345, "schema_version":1, "economic_mode_requested":true,
  "public_tickers_requested":true, "public_market_cloudflare_doh":true, "public_reward_requested":true,
  "public_reward_refresh_seconds":86400, "public_quote_refresh_seconds":1, "public_hour_refresh_seconds":86400,
  "public_market_max_attempts":5, "economic_market_refresh_seconds":60, "economic_market_lookback_minutes":719
})";
    std::ofstream(legacyPath, std::ios::binary) << legacy;
    std::filesystem::permissions(legacyPath, std::filesystem::perms::owner_read);
    RuntimePreferencesStore legacyStore(legacyPath);
    RuntimePreferences migrated;
    CHECK(legacyStore.load(&migrated, &error) && migrated == value && migrated.marketRefresh.maxObservationAgeSeconds == 120 &&
          migrated.rewardMaxObservationAgeSeconds == 120);
    {
        std::ifstream original(legacyPath, std::ios::binary);
        CHECK(std::string(std::istreambuf_iterator<char>(original), {}) == legacy);
    }
    CHECK(!std::filesystem::exists(directory / "read-only-v1-runtime.json.lock"));
    std::filesystem::permissions(legacyPath, std::filesystem::perms::owner_write, std::filesystem::perm_options::add);
    value.marketRefresh.maxObservationAgeSeconds = 86400;
    value.rewardMaxObservationAgeSeconds = 43;
    CHECK(store.save(value, &error));
    auto invalidRefresh = value;
    invalidRefresh.marketRefresh.hourSeconds = 0;
    CHECK(!store.save(invalidRefresh, &error));
    invalidRefresh = value;
    invalidRefresh.marketRefresh.maxAttempts = 6;
    CHECK(!store.save(invalidRefresh, &error));
    invalidRefresh = value;
    invalidRefresh.marketRefresh.maxObservationAgeSeconds = 0;
    CHECK(!store.save(invalidRefresh, &error));
    auto invalidTiming = value;
    invalidTiming.rewardRefreshSeconds = 59;
    CHECK(!store.save(invalidTiming, &error));
    invalidTiming = value;
    invalidTiming.rewardMaxObservationAgeSeconds = 86401;
    CHECK(!store.save(invalidTiming, &error));
    invalidTiming = value;
    invalidTiming.economicMarketTiming.lookbackMinutes = 720;
    CHECK(!store.save(invalidTiming, &error));
    RuntimePreferencesStore second(path);
    RuntimePreferences loaded;
    CHECK(second.load(&loaded, &error) && loaded == value);
    CHECK(loaded.economicModeRequested && loaded.publicTickersRequested && loaded.publicMarketCloudflareDoh &&
          loaded.publicRewardRequested && loaded.rewardRefreshSeconds == 86400 && loaded.rewardMaxObservationAgeSeconds == 43);
    value.workWaitMs = 50;
    value.economicModeRequested = false;
    value.publicTickersRequested = false;
    value.publicMarketCloudflareDoh = false;
    value.publicRewardRequested = false;
    value.rewardRefreshSeconds = 300;
    value.rewardMaxObservationAgeSeconds = 120;
    value.marketRefresh = {};
    value.economicMarketTiming = {};
    CHECK(store.save(value, &error));
    CHECK(!second.save(loaded, &error) && error.find("externally") != std::string::npos);
    CHECK(second.load(&loaded, &error) && loaded == value);
    CHECK(runtimePreferencesJson(loaded).find("economic_mode_requested") == std::string::npos);
    CHECK(runtimePreferencesJson(loaded).find("public_tickers_requested") == std::string::npos);
    CHECK(runtimePreferencesJson(loaded).find("public_reward_requested") == std::string::npos);
    CHECK(runtimePreferencesJson(loaded).find("public_reward_refresh_seconds") == std::string::npos);
    CHECK(runtimePreferencesJson(loaded).find("public_reward_max_observation_age_seconds") == std::string::npos);
    CHECK(runtimePreferencesJson(loaded).find("public_market_cloudflare_doh") == std::string::npos);
    CHECK(runtimePreferencesJson(loaded).find("public_quote_refresh_seconds") == std::string::npos);
    CHECK(runtimePreferencesJson(loaded).find("public_hour_refresh_seconds") == std::string::npos);
    CHECK(runtimePreferencesJson(loaded).find("public_market_max_attempts") == std::string::npos);
    CHECK(runtimePreferencesJson(loaded).find("economic_market_refresh_seconds") == std::string::npos);
    CHECK(runtimePreferencesJson(loaded).find("economic_market_lookback_minutes") == std::string::npos);
    auto lockPath = path; lockPath += ".lock";
    {
        RuntimePreferencesLease lease;
        CHECK(lease.acquire(lockPath));
        CHECK(!second.save(loaded, &error));
    }
    CHECK(second.save(loaded, &error));  // OS lease release, no stale lock stealing/removal
    { std::ofstream file(path); file << std::string(4097, 'x'); }
    CHECK(!second.load(&loaded, &error));
    CHECK(loaded == value);
    { std::ofstream file(path); file << "{\"schema_version\":99}"; }
    CHECK(!second.load(&loaded, &error));
    CHECK(!second.save(value, &error));
    std::ifstream file(path);
    CHECK(std::string(std::istreambuf_iterator<char>(file), {}) == "{\"schema_version\":99}");
}

static void publicTickerTests() {
    SettingsPanel root;
    root.open({});
    root.group=3;
    root.groupsFocused=false;
    root.field=2;
    CHECK(root.fields() == 7);
    CHECK(root.key('\r', {}) == SettingsResult::OpenRuntime);
    CHECK(root.runtimeSection()==RuntimeSettingsSection::PublicTickers);
    RuntimeContext context;
    context.running=true;
    context.cliNoMarket=true;
    RuntimePreferences original;
    original.workWaitMs=123;
    original.historyEnabled=false;
    root.runtime.open(original,context,RuntimeSettingsSection::PublicTickers);
    const auto save=[&](const RuntimePreferences &value,std::string *) {
        CHECK(value.publicTickersRequested && !value.economicModeRequested);
        CHECK(value.workWaitMs==123 && !value.historyEnabled);
        return true;
    };
    CHECK(root.runtime.render(60,12,ColorLevel::None).find("> Public tickers [off]")!=std::string::npos);
    const auto narrowBrowse=root.runtime.render(20,12,ColorLevel::None);
    CHECK(narrowBrowse.find("> Tickers [off]")!=std::string::npos);
    CHECK(narrowBrowse.find("Session req: off")!=std::string::npos && narrowBrowse.find("CLI: --no-market")!=std::string::npos);
    CHECK(narrowBrowse.find("Polling unavailable")!=std::string::npos && narrowBrowse.find("Next explicit run")!=std::string::npos);
    CHECK(narrowBrowse.find("Latest refs only")!=std::string::npos && narrowBrowse.find("Manual+public clash")!=std::string::npos);
    root.key(' ',{},save);
    root.key('v',{},save);
    const auto review=root.runtime.render(80,16,ColorLevel::None);
    CHECK(review.find("Public tickers: off -> on")!=std::string::npos);
    CHECK(review.find("--no-market")!=std::string::npos);
    CHECK(review.find("Polling unavailable")!=std::string::npos);
    const auto narrowReview=root.runtime.render(20,12,ColorLevel::None);
    CHECK(narrowReview.find("Ticker: off -> on")!=std::string::npos && narrowReview.find("Polling unavailable")!=std::string::npos);
    CHECK(narrowReview.find("Gate PEARL_USDT")!=std::string::npos && narrowReview.find("Kraken USDT/USD")!=std::string::npos);
    CHECK(narrowReview.find("Manual+public clash")!=std::string::npos);
    CHECK(narrowReview.find("Arrows Enter Esc Q")!=std::string::npos);
    CHECK(std::count(narrowReview.begin(),narrowReview.end(),'\n')<12);
    root.key('\r',{},save);
    CHECK(root.runtime.active.publicTickersRequested && !root.runtime.context.effective.publicTickersRequested);
    CHECK(root.runtime.message=="Request saved.");
    root.key(' ',{},save);
    root.key(27,{},save);
    root.key('d',{},save);
    CHECK(!root.runtime.visible && root.runtime.active.publicTickersRequested && !root.runtime.dirty());
    const auto english=i18n::marketTickerSettingsMessage("en",i18n::MarketTickerSettingsKey::Entry);
    const auto fallback=i18n::marketTickerSettingsMessage("zh-Hans",i18n::MarketTickerSettingsKey::Entry);
    CHECK(english.review==i18n::ReviewStatus::Source && !english.fallback && fallback.fallback && english.text==fallback.text);
    context.publicTickerRuntimeAvailable=true;
    root.runtime.open(original,context,RuntimeSettingsSection::PublicTickers);
    CHECK(root.runtime.render(80,16,ColorLevel::None).find("Launch with --allow-public-tickers")!=std::string::npos);
    CHECK(root.runtime.render(20,12,ColorLevel::None).find("Launch opt-in")!=std::string::npos);
}

static void marketRefreshTests(const std::filesystem::path &directory) {
    SettingsPanel root;
    root.open({});
    root.group=3;
    root.groupsFocused=false;
    root.field=3;
    CHECK(root.render(80,16,ColorLevel::None).find("> Market refresh [Enter]")!=std::string::npos);
    CHECK(root.key('\r',{})==SettingsResult::OpenRuntime);
    CHECK(root.runtimeSection()==RuntimeSettingsSection::MarketRefresh);
    RuntimeContext context;
    context.running=true;
    context.cliNoMarket=true;
    context.effective.marketRefresh.maxAttempts=2;
    context.effective.marketRefresh.maxObservationAgeSeconds=99;
    const auto path=directory/"market-refresh-runtime.json";
    RuntimePreferencesStore store(path);
    openRuntimeControls(&root,&store,context);
    auto &panel=root.runtime;
    unsigned saves=0;
    const auto save=[&](const RuntimePreferences &value,std::string *error){
        ++saves;
        return store.save(value,error);
    };
    for(const auto &invalid : {"0","-1","1.5","86401","86400000000000000","one"}){
        panel.key('\r',save);
        for(unsigned char key : std::string(invalid)) panel.key(key,save);
        panel.key('\r',save);
        CHECK(panel.page==RuntimeSettingsPage::EditRefresh&&!panel.dirty()&&panel.message=="Enter 1 to 86400 s.");
        panel.key(27,save);
    }
    panel.key('\r',save);
    panel.key('1',save);
    panel.key(0xE4,save);
    panel.key('\r',save);
    CHECK(panel.page==RuntimeSettingsPage::EditRefresh&&!panel.dirty());
    panel.key(27,save);
    const auto enter = [&](const std::string &digits){
        panel.key('\r',save);
        for(unsigned char key : digits) panel.key(key,save);
        panel.key('\r',save);
    };
    panel.key(kKeyBackTab,save);
    for (const int columns : {60,80}) {
        const auto shortBrowse=panel.render(columns,12,ColorLevel::None);
        CHECK(shortBrowse.find("> Maximum observation age 120 s")!=std::string::npos);
        CHECK(shortBrowse.find("This launch: --no-market withholds both sources.")!=std::string::npos);
        CHECK(shortBrowse.find("Applies to the next explicit mining session.")!=std::string::npos);
        CHECK(shortBrowse.find("Session maximum observation age 99 s")!=std::string::npos);
    }
    const auto ageBrowse=panel.render(20,12,ColorLevel::None);
    CHECK(ageBrowse.find("> Max age 120s")!=std::string::npos && ageBrowse.find("Run age 99s")!=std::string::npos);
    for (const auto invalid : {"0","86401","1.5","-1"}) {
        enter(invalid);
        CHECK(panel.page==RuntimeSettingsPage::EditRefresh && !panel.dirty());
        panel.key(27,save);
    }
    panel.key(kKeyBackTab,save);
    const auto attemptsBrowse=panel.render(80,16,ColorLevel::None);
    CHECK(attemptsBrowse.find("> Attempts per cycle 3")!=std::string::npos &&
          attemptsBrowse.find("Session attempts per cycle 2")!=std::string::npos);
    panel.key('\r',save);
    const auto attemptsEdit=panel.render(80,12,ColorLevel::None);
    CHECK(panel.input=="3" && attemptsEdit.find("including the first attempt. Default 3.")!=std::string::npos);
    panel.key('5',save);
    panel.key(27,save);
    CHECK(!panel.dirty());
    for (const auto &invalid : {"0", "6", "-1", "1.5", "3x", "one"}) {
        enter(invalid);
        CHECK(panel.page==RuntimeSettingsPage::EditRefresh && panel.message=="Enter 1 to 5." && !panel.dirty());
        panel.key(27,save);
    }
    panel.key('\t',save);
    enter("17");
    panel.key('\t',save);
    enter("37");
    panel.key('\t',save);
    enter("86400");
    panel.key(kKeyDown,save);
    enter("5");
    const auto narrowBrowse=panel.render(20,12,ColorLevel::None);
    CHECK(narrowBrowse.find("1h feeds 86400 s")!=std::string::npos &&
          narrowBrowse.find("> Attempts/cycle 5")!=std::string::npos && narrowBrowse.find("Run attempts 2")!=std::string::npos);
    CHECK(narrowBrowse.find("Run 60/60s")!=std::string::npos && narrowBrowse.find("CLI: --no-market")!=std::string::npos);
    CHECK(narrowBrowse.find("Next explicit run")!=std::string::npos);
    panel.key('v',save);
    const auto review=panel.render(80,16,ColorLevel::None);
    CHECK(review.find("Latest refresh 60 -> 37 s")!=std::string::npos &&
          review.find("1h refresh 60 -> 86400 s")!=std::string::npos &&
          review.find("Attempts per cycle 3 -> 5")!=std::string::npos);
    CHECK(review.find("--no-market")!=std::string::npos && saves==0 && !std::filesystem::exists(path));
    const auto narrowReview=panel.render(20,12,ColorLevel::None);
    CHECK(narrowReview.find("Latest 60>37s")!=std::string::npos && narrowReview.find("1h 60>86400s")!=std::string::npos);
    CHECK(narrowReview.find("Attempts 3>5")!=std::string::npos && narrowReview.find("Age 120>17s")!=std::string::npos);
    CHECK(review.find("Maximum observation age 120 -> 17 s")!=std::string::npos);
    CHECK(narrowReview.find("Next explicit run")!=std::string::npos && narrowReview.find("Arrows Enter Esc Q")!=std::string::npos);
    CHECK(std::count(narrowReview.begin(),narrowReview.end(),'\n')<12);
    panel.key('\r',save);
    CHECK(saves==1 && !panel.dirty() && panel.message=="Refresh saved.");
    CHECK(panel.render(20,12,ColorLevel::None).find("Refresh saved.")!=std::string::npos);
    CHECK(panel.context.effective.marketRefresh == context.effective.marketRefresh);
    const auto savedBrowse=panel.render(80,12,ColorLevel::None);
    CHECK(savedBrowse.find("Session intervals | Latest 60 s | 1h 60 s")!=std::string::npos &&
          savedBrowse.find("Session attempts per cycle 2")!=std::string::npos &&
          savedBrowse.find("Attempts per cycle 5")!=std::string::npos);
    RuntimePreferences reloaded;
    CHECK(store.load(&reloaded,nullptr) && reloaded==panel.active);
    CHECK(reloaded.marketRefresh.latestSeconds==37 && reloaded.marketRefresh.hourSeconds==86400 && reloaded.marketRefresh.maxAttempts==5);
    CHECK(reloaded.marketRefresh.maxObservationAgeSeconds==17);
    CHECK(!reloaded.economicModeRequested && !reloaded.publicTickersRequested);
    CHECK(effectiveRuntimePreferences(reloaded,context).marketRefresh==reloaded.marketRefresh);
    enter("1");
    panel.key('v',save);
    CHECK(panel.render(80,16,ColorLevel::None).find("Attempts per cycle 5 -> 1")!=std::string::npos);
    panel.key(27,save);
    panel.key(27,save);
    CHECK(panel.key('d',save)==RuntimeSettingsResult::Close && !panel.dirty() && saves==1);
    CHECK(store.load(&reloaded,nullptr) && reloaded.marketRefresh.maxAttempts==5);
}

static void marketDnsTests(const std::filesystem::path &directory) {
    SettingsPanel root;
    root.open({});
    root.group = 3;
    root.groupsFocused = false;
    root.field = 4;
    root.key(kKeyDown, {});
    CHECK(root.field == 5 && root.runtimeSection() == RuntimeSettingsSection::MarketDns);
    CHECK(root.render(80, 16, ColorLevel::None).find("> Market DNS [Enter]") != std::string::npos);
    CHECK(root.key('\r', {}) == SettingsResult::OpenRuntime);
    RuntimeContext context;
    context.running = true;
    context.cliNoMarket = true;
    const auto path = directory / "market-dns-runtime.json";
    RuntimePreferencesStore store(path);
    openRuntimeControls(&root, &store, context);
    auto &panel = root.runtime;
    const auto save = [&](const RuntimePreferences &value, std::string *error) { return store.save(value, error); };
    CHECK(panel.render(20, 12, ColorLevel::None).find("> System DNS") != std::string::npos);
    CHECK(panel.render(20, 12, ColorLevel::None).find("Polling unavailable") != std::string::npos);
    panel.context.publicTickerRuntimeAvailable = true;
    CHECK(panel.render(80, 16, ColorLevel::None).find("next authorized Dashboard market launch") != std::string::npos);
    panel.key(' ', save);
    CHECK(panel.render(20, 12, ColorLevel::None).find("> Cloudflare DoH") != std::string::npos);
    panel.key('v', save);
    const auto review = panel.render(80, 16, ColorLevel::None);
    CHECK(review.find("System DNS -> Cloudflare DoH") != std::string::npos);
    CHECK(review.find("--no-market") != std::string::npos && !std::filesystem::exists(path));
    panel.key('\r', save);
    RuntimePreferences loaded;
    CHECK(store.load(&loaded, nullptr) && loaded.publicMarketCloudflareDoh && loaded == panel.active);
    CHECK(!loaded.publicTickersRequested && !loaded.economicModeRequested && !panel.context.effective.publicMarketCloudflareDoh);
    panel.key(' ', save);
    panel.key(27, save);
    panel.key('d', save);
    CHECK(store.load(&loaded, nullptr) && loaded.publicMarketCloudflareDoh && !panel.visible);
}

static void publicRewardTests(const std::filesystem::path &directory) {
    SettingsPanel root;
    root.open({});
    root.group = 3;
    root.groupsFocused = false;
    root.field = 5;
    root.key(kKeyDown, {});
    CHECK(root.field == 6 && root.runtimeSection() == RuntimeSettingsSection::PublicReward);
    CHECK(root.render(80, 16, ColorLevel::None).find("> Pearl block subsidy [Enter]") != std::string::npos);
    CHECK(root.render(20, 12, ColorLevel::None).find("> Pearl subsidy") != std::string::npos);
    CHECK(root.key('\r', {}) == SettingsResult::OpenRuntime);
    RuntimeContext context;
    context.cliNoMarket = true;
    const auto path = directory / "subsidy-runtime.json";
    context.running = true;
    context.effective.rewardMaxObservationAgeSeconds = 89;
    RuntimePreferencesStore store(path);
    openRuntimeControls(&root, &store, context);
    auto &panel = root.runtime;
    const auto save = [&](const RuntimePreferences &value, std::string *error) { return store.save(value, error); };
    const auto edit = [&](std::string_view digits) {
        panel.key('\r', save);
        for (char key : digits) panel.key(key, save);
        panel.key('\r', save);
    };
    CHECK(!panel.active.publicRewardRequested && panel.active.rewardRefreshSeconds == 300);
    panel.key(' ', save);
    panel.key(kKeyDown, save);
    for (const auto *invalid : {"59", "86401", "60.0", "-60", "60x"}) {
        edit(invalid);
        CHECK(panel.page == RuntimeSettingsPage::EditRefresh && panel.message == "Enter 60 to 86400 s.");
        CHECK(panel.draft.rewardRefreshSeconds == 300);
        panel.key(27, save);
    }
    edit("60");
    panel.key(kKeyDown, save);
    panel.key('\r', save);
    CHECK(panel.render(90, 18, ColorLevel::None).find("index update must be within 30 minutes") != std::string::npos);
    panel.key(27, save);
    for (const auto *invalid : {"0", "86401", "1.5", "-1", "1x"}) {
        edit(invalid);
        CHECK(panel.page == RuntimeSettingsPage::EditRefresh && panel.message == "Enter 1 to 86400 s.");
        CHECK(panel.draft.rewardMaxObservationAgeSeconds == 120);
        panel.key(27, save);
    }
    edit("1");
    const auto compact = panel.render(30, 12, ColorLevel::None);
    CHECK(compact.find("> Max age 1s") != std::string::npos && compact.find("Run age 89s") != std::string::npos);
    CHECK(compact.find("--allow-public-reward") != std::string::npos && compact.find("Polling unavailable") != std::string::npos);
    for (bool suppressed : {false, true}) {
        panel.context.cliNoMarket = suppressed;
        std::string narrow = panel.render(20, 12, ColorLevel::None);
        narrow.erase(std::remove(narrow.begin(), narrow.end(), '\n'), narrow.end());
        CHECK(narrow.find("--allow-public-reward") != std::string::npos && narrow.find("--no-market") != std::string::npos);
        CHECK(narrow.find("Polling unavailable") != std::string::npos && narrow.find("Run age 89s") != std::string::npos);
    }
    panel.key('v', save);
    const auto review = panel.render(90, 18, ColorLevel::None);
    CHECK(review.find("Request off -> on") != std::string::npos && review.find("Refresh 300 -> 60 s") != std::string::npos);
    CHECK(review.find("Maximum observation age 120 -> 1 s") != std::string::npos);
    CHECK(panel.render(30, 12, ColorLevel::None).find("Age 120>1s") != std::string::npos);
    CHECK(review.find("--allow-public-reward") != std::string::npos && review.find("--no-market") != std::string::npos);
    CHECK(!std::filesystem::exists(path) && !panel.context.effective.publicRewardRequested);
    panel.key('\r', save);
    RuntimePreferences loaded;
    CHECK(store.load(&loaded, nullptr) && loaded == panel.active && loaded.publicRewardRequested && loaded.rewardRefreshSeconds == 60);
    CHECK(loaded.rewardMaxObservationAgeSeconds == 1 && panel.context.effective.rewardMaxObservationAgeSeconds == 89);
    CHECK(loaded.marketRefresh.maxObservationAgeSeconds == 120 && !loaded.economicModeRequested && !loaded.publicTickersRequested && !panel.dirty());
    edit("86400");
    CHECK(panel.draft.rewardMaxObservationAgeSeconds == 86400);
    panel.key(kKeyUp, save);
    edit("86400");
    CHECK(panel.draft.rewardRefreshSeconds == 86400);
    panel.key(27, save);
    CHECK(panel.key('d', save) == RuntimeSettingsResult::Close);
    openRuntimeControls(&root, &store, context);
    CHECK(panel.active == loaded && !panel.dirty());
    panel.key(kKeyBackTab, save);
    edit("120");
    panel.key('v', save);
    panel.key('\r', save);
    CHECK(store.load(&loaded, nullptr) && loaded.rewardMaxObservationAgeSeconds == 120 && loaded.publicRewardRequested);
    CHECK(runtimePreferencesJson(loaded).find("public_reward_max_observation_age_seconds") == std::string::npos);
}

static void independentTargets(const std::filesystem::path &directory) {
    SettingsPanel panel;
    panel.open({});
    panel.draft.refreshMs = 1000;
    panel.group = 1;
    panel.groupsFocused = false;
    unsigned uiSaves = 0;
    auto uiSave = [&](const UiPreferences &, std::string *) { ++uiSaves; return true; };
    CHECK(panel.key('\r', uiSave) == SettingsResult::OpenRuntime);
    RuntimePreferencesStore store(directory / "separate-runtime.json");
    openRuntimeControls(&panel, &store, {});
    CHECK(panel.runtime.visible && panel.dirty());
    panel.key('\t', uiSave);
    panel.key(' ', uiSave);
    panel.key('v', uiSave);
    panel.key('\r', uiSave, [&](const RuntimePreferences &p, std::string *error) { return store.save(p, error); });
    CHECK(!panel.runtime.active.historyEnabled && panel.active.refreshMs == 500 && panel.draft.refreshMs == 1000 && uiSaves == 0);
    panel.key(27, uiSave);
    CHECK(!panel.runtime.visible && panel.visible && panel.dirty());
}

static void economicTimingTests(const std::filesystem::path &directory) {
    SettingsPanel root;
    root.open({});
    root.group=3;
    root.groupsFocused=false;
    root.field=4;
    CHECK(root.render(88,18,ColorLevel::None).find("> Economic market timing [Enter]")!=std::string::npos);
    CHECK(root.render(20,12,ColorLevel::None).find("> Economic timing")!=std::string::npos);
    CHECK(root.key('\r',{})==SettingsResult::OpenRuntime&&root.runtimeSection()==RuntimeSettingsSection::EconomicMarketTiming);
    const auto path=directory/"economic-timing.json";
    {std::ofstream file(path);file<<R"({"schema_version":1,"public_hour_refresh_seconds":180})";}
    RuntimePreferencesStore store(path);
    RuntimeContext context;
    context.cliNoMarket=true;
    openRuntimeControls(&root,&store,context);
    auto &panel=root.runtime;
    unsigned writes=0;
    const auto save=[&](const RuntimePreferences &value,std::string *error){++writes;return store.save(value,error);};
    const auto edit=[&](std::string_view digits){
        panel.key('\r',save);
        for(unsigned char key : digits)panel.key(key,save);
        panel.key('\r',save);
    };
    CHECK(panel.active.economicMarketTiming==EconomicMarketTiming{}&&!panel.active.economicModeRequested);
    edit("59");
    CHECK(panel.page==RuntimeSettingsPage::EditRefresh&&panel.message=="Enter 60 to 86400 s."&&!panel.dirty());
    panel.key(27,save);
    edit(" ninety");
    CHECK(panel.page==RuntimeSettingsPage::EditRefresh&&!panel.dirty());
    panel.key(27,save);
    edit("75");
    panel.key('\t',save);
    edit("720");
    CHECK(panel.page==RuntimeSettingsPage::EditRefresh&&panel.message=="Enter 1 to 719 min.");
    panel.key(27,save);
    edit("61");
    panel.key('v',save);
    const auto review=panel.render(88,16,ColorLevel::None);
    CHECK(review.find("Economic refresh 3600 -> 75 s")!=std::string::npos&&
          review.find("Economic lookback 480 -> 61 min")!=std::string::npos&&writes==0);
    const auto narrow=panel.render(20,12,ColorLevel::None);
    CHECK(narrow.find("Refresh 3600>75s")!=std::string::npos&&narrow.find("Lookback 480>61m")!=std::string::npos);
    CHECK(narrow.find("Setup required")!=std::string::npos&&narrow.find("CLI: --no-market")!=std::string::npos);
    panel.key('\r',save);
    RuntimePreferences loaded;
    CHECK(writes==1&&panel.message=="Timing saved."&&store.load(&loaded,nullptr)&&loaded==panel.active);
    CHECK(panel.render(20,12,ColorLevel::None).find("Timing saved.")!=std::string::npos);
    CHECK(loaded.economicMarketTiming.refreshSeconds==75&&loaded.economicMarketTiming.lookbackMinutes==61&&
          loaded.marketRefresh.hourSeconds==180&&!loaded.economicModeRequested&&!loaded.publicTickersRequested);
    edit("719");
    panel.key(27,save);
    panel.key('d',save);
    CHECK(!panel.visible&&writes==1&&!panel.dirty());
}

int main() {
    const auto directory = std::filesystem::path(makeScratchDir("runtime-preferences"));
    panelTests();
    publicTickerTests();
    storeTests(directory);
    marketRefreshTests(directory);
    marketDnsTests(directory);
    publicRewardTests(directory);
    economicTimingTests(directory);
    independentTargets(directory);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);  // only this test's newly created synthetic directory
    return finishTests("product_runtime_settings");
}
