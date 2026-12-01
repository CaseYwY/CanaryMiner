// Synthetic policy, frozen worker arguments and donation isolation. No device, network, helper or store access.
#include "../src/product/pool_tls_runtime_policy.h"
#include "../src/product/pool_tls_migration.h"
#include "../src/product/product_cli.h"
#include "../src/product/supervisor.h"
#include "../src/product/fee_session.h"
#include "product_test_util.h"
#include <algorithm>

using namespace om;
int main(){
    ProductConfig config;config.donation=false;
    PoolEntry pool;std::string error;
    CHECK(parsePoolSpec("stratum+ssl://POOL-fixture.invalid:443",&pool,&error));
    CHECK(pool.tls&&pool.host=="pool-fixture.invalid"&&pool.port==443);
    config.pools={pool};
    PoolSecurityPreferences saved;PoolTlsRuntimePolicy policy;
    CHECK(resolvePoolTlsRuntimePolicy(config,saved,true,true,&policy,&error));
    CHECK(policy.tls&&policy.host=="pool-fixture.invalid"&&policy.port==443&&policy.frozenUrl=="stratum+ssl://pool-fixture.invalid:443"&&policy.fallbackUrl.empty());
    const auto original=policy;
    CHECK(!resolvePoolTlsRuntimePolicy(config,saved,true,false,&policy,&error)&&error.find("no TCP fallback")!=error.npos);
    CHECK(policy.frozenUrl==original.frozenUrl&&policy.tls==original.tls);
    CHECK(!resolvePoolTlsRuntimePolicy(config,saved,false,true,&policy,&error));
    auto donated=config;donated.donation=true;
    CHECK(!resolvePoolTlsRuntimePolicy(donated,saved,true,true,&policy,&error)&&error.find("--no-donation")!=error.npos);
    CHECK(!resolvePoolTlsRuntimePolicy(config,saved,true,true,nullptr,&error));
    for(const auto &bad:std::vector<std::string>{"stratum+ssl://127.0.0.1:1","stratum+ssl://[::1]:1","stratum+ssl://pool_fixture.invalid:1",
        "stratum+ssl://pool..invalid:1","stratum+ssl://pool.invalid.:1","stratum+ssl://-pool.invalid:1","stratum+ssl://pool-.invalid:1",
        "stratum+ssl://user@pool.invalid:1","stratum+ssl://pool.invalid:1/path","stratum+ssl://pool.invalid:0","stratum+ssl://pool.invalid:65536",
        "stratum+ssl://stratum+tcp://pool.invalid:1","stratum+ssl://"+std::string(64,'a')+".invalid:1",std::string("stratum+ssl://pool\0.invalid:1",26)}){
        auto unchanged=pool;
        CHECK(!parsePoolSpec(bad,&unchanged,&error));
        CHECK(unchanged.host==pool.host&&unchanged.port==pool.port&&unchanged.tls);
    }
    CHECK(parsePoolSpec("stratum+tcp://pool-fixture.invalid:1",&config.pools[0],&error));
    CHECK(resolvePoolTlsRuntimePolicy(config,saved,false,false,&policy,&error)&&!policy.tls&&policy.frozenUrl.empty());
    saved.users[0]={PoolSecurityMode::StrictTls,"stratum+ssl://pool-fixture.invalid:443",{},false};
    CHECK(resolvePoolTlsRuntimePolicy(config,saved,true,true,&policy,&error)&&policy.tls&&policy.port==443);
    CHECK(config.pools[0].port==1&&!config.pools[0].tls); // pure resolution never mutates source configuration
    auto conflict=saved;conflict.users[0].tlsUrl="stratum+ssl://other-fixture.invalid:443";
    CHECK(!resolvePoolTlsRuntimePolicy(config,conflict,true,true,&policy,&error)&&error.find("credentials cannot be redirected")!=error.npos);
    auto explicitConfig=config;explicitConfig.pools[0]=pool;explicitConfig.pools[0].port=444;
    CHECK(!resolvePoolTlsRuntimePolicy(explicitConfig,saved,true,true,&policy,&error)&&error.find("conflict")!=error.npos);
    explicitConfig.pools[0].port=443;
    CHECK(resolvePoolTlsRuntimePolicy(explicitConfig,saved,true,true,&policy,&error));
    auto prefer=saved;prefer.users[0].mode=PoolSecurityMode::PreferTls;
    CHECK(resolvePoolTlsRuntimePolicy(config,prefer,true,true,&policy,&error)&&policy.tls&&policy.port==443&&policy.fallbackUrl.empty());
    prefer.users[0].plaintextUrl="stratum+tcp://pool-fixture.invalid:2";
    CHECK(resolvePoolTlsRuntimePolicy(config,prefer,true,true,&policy,&error)&&policy.fallbackUrl.empty());
    prefer.users[0].plaintextConsent=true;
    CHECK(resolvePoolTlsRuntimePolicy(config,prefer,true,true,&policy,&error)&&policy.fallbackUrl==prefer.users[0].plaintextUrl);
    CHECK(config.pools[0].port==1&&!config.pools[0].tls); // the separately consented TCP port is not inferred from config
    const auto consented=policy;
    CHECK(!resolvePoolTlsRuntimePolicy(config,prefer,false,true,&policy,&error));
    CHECK(policy.fallbackUrl==consented.fallbackUrl&&policy.frozenUrl==consented.frozenUrl);
    CHECK(!resolvePoolTlsRuntimePolicy(config,prefer,true,false,&policy,&error));
    donated=config;donated.donation=true;
    CHECK(!resolvePoolTlsRuntimePolicy(donated,prefer,true,true,&policy,&error));
    // An explicit SSL URL suppresses saved fallback permission but still detects conflicting saved endpoints.
    CHECK(resolvePoolTlsRuntimePolicy(explicitConfig,prefer,true,true,&policy,&error)&&policy.tls&&policy.fallbackUrl.empty());
    explicitConfig.pools[0].port=444;
    CHECK(!resolvePoolTlsRuntimePolicy(explicitConfig,prefer,true,true,&policy,&error));
    explicitConfig.pools[0].port=443;
    for(const auto &url:std::vector<std::string>{"stratum+tcp://other-fixture.invalid:2","stratum+ssl://pool-fixture.invalid:2",
        "stratum+tcp://POOL-fixture.invalid:2","stratum+tcp://pool-fixture.invalid:02",""}){
        auto invalid=prefer;invalid.users[0].plaintextUrl=url;
        CHECK(!resolvePoolTlsRuntimePolicy(config,invalid,true,true,&policy,&error));
    }
    auto wrongTls=prefer;wrongTls.users[0].tlsUrl="stratum+ssl://other-fixture.invalid:443";
    CHECK(!resolvePoolTlsRuntimePolicy(config,wrongTls,true,true,&policy,&error));
    auto unavailable=saved;unavailable.donation=saved.users[0];
    CHECK(!resolvePoolTlsRuntimePolicy(config,unavailable,true,true,&policy,&error));
    unavailable=saved;unavailable.donation.tlsUrl=saved.users[0].tlsUrl;
    CHECK(resolvePoolTlsRuntimePolicy(config,unavailable,true,true,&policy,&error)&&policy.tls&&policy.fallbackUrl.empty());
    unavailable=saved;unavailable.donation.plaintextUrl=prefer.users[0].plaintextUrl;
    CHECK(resolvePoolTlsRuntimePolicy(config,unavailable,true,true,&policy,&error)&&policy.tls&&policy.fallbackUrl.empty());
    unavailable.users[0]=PoolSecurityRule{};unavailable.donation.tlsUrl=saved.users[0].tlsUrl;
    CHECK(resolvePoolTlsRuntimePolicy(config,unavailable,false,false,&policy,&error)&&!policy.tls&&policy.fallbackUrl.empty());
    unavailable=saved;unavailable.users.push_back(saved.users[0]);
    CHECK(!resolvePoolTlsRuntimePolicy(config,unavailable,true,true,&policy,&error));
    unavailable=saved;unavailable.users.clear();
    CHECK(!resolvePoolTlsRuntimePolicy(config,unavailable,true,true,&policy,&error));
    auto multiple=config;multiple.pools.push_back(pool);
    CHECK(!resolvePoolTlsRuntimePolicy(multiple,saved,true,true,&policy,&error));
    multiple.pools[1].tls=false;
    CHECK(resolvePoolTlsRuntimePolicy(multiple,saved,true,true,&policy,&error)&&policy.tls);
    auto missing=config;missing.pools.clear();
    CHECK(!resolvePoolTlsRuntimePolicy(missing,saved,true,true,&policy,&error));

    // Parent-frozen TLS survives a changed TCP port; a different host or removed pool never inherits credentials.
    config.pools[0].account="fixture_account";config.pools[0].compression="off";
    config.pools[0].targetSemantics="final-adjusted-bound";
    const auto frozen=std::string("stratum+ssl://pool-fixture.invalid:443");
    const auto fallback=prefer.users[0].plaintextUrl;
    auto sourceTcp=config;
    CHECK(applyFrozenPoolTlsEndpoint(frozen,&sourceTcp,fallback));
    CHECK(sourceTcp.pools[0].tls&&sourceTcp.pools[0].port==443&&sourceTcp.pools[0].account=="fixture_account");
    // Once source configuration is explicit SSL, even the same peer cannot inherit weaker frozen consent.
    CHECK(!applyFrozenPoolTlsEndpoint(frozen,&sourceTcp,fallback));
    for(const auto &url:std::vector<std::string>{"stratum+tcp://other-fixture.invalid:2","stratum+ssl://pool-fixture.invalid:2",
        "stratum+tcp://POOL-fixture.invalid:2","stratum+tcp://pool-fixture.invalid:02","stratum+tcp://pool-fixture.invalid:2/path"}){
        auto unchanged=config;
        CHECK(!applyFrozenPoolTlsEndpoint(frozen,&unchanged,url));
        CHECK(!unchanged.pools[0].tls&&unchanged.pools[0].port==1&&unchanged.pools[0].account=="fixture_account");
    }
    CHECK(applyFrozenPoolTlsEndpoint(frozen,&config));
    CHECK(config.pools[0].tls&&config.pools[0].port==443&&config.pools[0].account=="fixture_account"&&
        config.pools[0].compression=="off"&&config.pools[0].targetSemantics=="final-adjusted-bound");
    for(unsigned mode=0;mode<4;++mode){
        auto changed=config;
        if(mode==0)changed.pools.clear();
        if(mode==1)changed.pools[0].host="other-fixture.invalid";
        if(mode==2)changed.donation=true;
        CHECK(!applyFrozenPoolTlsEndpoint(mode==3?"stratum+tcp://pool-fixture.invalid:443":frozen,&changed));
        CHECK(mode==0?changed.pools.empty():changed.pools[0].port==config.pools[0].port);
    }
    WorkerSeed seed;seed.index=2;seed.uuid="GPU-synthetic-fixture";
    for (const char *filename : {"--api-port", "--no-dashboard"}) {
        const char *command[] = {"canary-miner", "run", "--config", filename, "--api-port", "8765"};
        constexpr int count = sizeof(command) / sizeof(command[0]);
        CliParse launch;
        CHECK(parseProductCli(count, command, &launch, nullptr));
        const auto child = workerArgs(supervisorUserArguments(count, command, launch, {}), seed, 9000);
        CHECK(child.size() >= 3 && child[1] == "--config" && child[2] == "./" + std::string(filename));
        CHECK(std::find(child.begin(), child.end(), "8765") == child.end());
        CHECK(std::find(child.begin(), child.end(), "9000") != child.end());
    }
    const std::vector<std::string> rawArgs={"run","--config","fixture.json","--worker-pool-tls","stratum+ssl://old.invalid:1",
        "--worker-pool-fallback","stratum+tcp://old.invalid:1","--work-wait-ms","4"};
    const auto args=workerArgs(rawArgs,seed,9000,7,frozen);
    const auto found=std::find(args.begin(),args.end(),"--worker-pool-tls");
    CHECK(found!=args.end()&&found+1!=args.end()&&*(found+1)==frozen);
    CHECK(std::count(args.begin(),args.end(),"--worker-pool-tls")==1&&std::count(args.begin(),args.end(),"--no-donation")==1);
    CHECK(std::find(args.begin(),args.end(),"stratum+ssl://old.invalid:1")==args.end());
    CHECK(std::find(args.begin(),args.end(),"--worker-pool-fallback")==args.end());
    CHECK(std::find(args.begin(),args.end(),"stratum+tcp://old.invalid:1")==args.end());
    CHECK(std::find(args.begin(),args.end(),"fixture.json")!=args.end());
    const auto preferArgs=workerArgs(rawArgs,seed,9000,7,frozen,fallback);
    const auto consent=std::find(preferArgs.begin(),preferArgs.end(),"--worker-pool-fallback");
    CHECK(consent!=preferArgs.end()&&consent+1!=preferArgs.end()&&*(consent+1)==fallback);
    CHECK(std::count(preferArgs.begin(),preferArgs.end(),"--worker-pool-fallback")==1&&
        std::count(preferArgs.begin(),preferArgs.end(),"--worker-pool-tls")==1&&std::count(preferArgs.begin(),preferArgs.end(),"--no-donation")==1);
    CHECK(std::find(preferArgs.begin(),preferArgs.end(),"stratum+tcp://old.invalid:1")==preferArgs.end());
    CHECK(effectiveConfigText(config,"fixture").find("stratum+ssl://pool-fixture.invalid:443")!=std::string::npos);

    // The secure preset is explicit strict TLS, including saved Prefer-TLS and worker restart boundaries.
    {
        ProductConfig secure;secure.donation=false;secure.pools.resize(1);
        CHECK(parsePoolSpec("kryptex-tls",&secure.pools[0],&error));
        PoolSecurityPreferences preferPreset;
        preferPreset.users[0]={PoolSecurityMode::PreferTls,"stratum+ssl://prl-us.kryptex.network:8048",
                              "stratum+tcp://prl-us.kryptex.network:7048",true};
        PoolTlsRuntimePolicy presetPolicy;
        CHECK(resolvePoolTlsRuntimePolicy(secure,preferPreset,true,true,&presetPolicy,&error));
        CHECK(presetPolicy.frozenUrl==preferPreset.users[0].tlsUrl&&presetPolicy.fallbackUrl.empty());
        CHECK(!resolvePoolTlsRuntimePolicy(secure,preferPreset,true,false,&presetPolicy,&error));
        auto differentPort=preferPreset;differentPort.users[0].tlsUrl="stratum+ssl://prl-us.kryptex.network:444";
        CHECK(!resolvePoolTlsRuntimePolicy(secure,differentPort,true,true,&presetPolicy,&error));
        auto second=secure;second.pools.insert(second.pools.begin(),PoolEntry{});
        CHECK(!resolvePoolTlsRuntimePolicy(second,PoolSecurityPreferences{},true,true,&presetPolicy,&error));
        CHECK(!applyFrozenPoolTlsEndpoint(presetPolicy.frozenUrl,&secure,preferPreset.users[0].plaintextUrl));
        CHECK(applyFrozenPoolTlsEndpoint(presetPolicy.frozenUrl,&secure));
        CHECK(secure.pools[0].preset=="kryptex"&&secure.pools[0].tls&&poolPresetSpeaksV2(secure.pools[0].preset));
        const auto presetArgs=workerArgs({"--pool","kryptex-tls"},seed,9000,7,presetPolicy.frozenUrl,presetPolicy.fallbackUrl);
        CHECK(std::find(presetArgs.begin(),presetArgs.end(),presetPolicy.frozenUrl)!=presetArgs.end());
        CHECK(std::count(presetArgs.begin(),presetArgs.end(),"--no-donation")==1&&
              std::find(presetArgs.begin(),presetArgs.end(),"--worker-pool-fallback")==presetArgs.end());
    }

    // The migration proposal follows the configured first tuple, and the saved rule uses existing strict admission.
    {
        ProductConfig legacy;
        legacy.donation=false;
        CHECK(poolTlsMigrationCandidate(legacy)==PoolTlsMigrationCandidate::None);
        legacy.pools.resize(1);
        CHECK(parsePoolSpec("kryptex",&legacy.pools.front(),&error));
        const auto candidate=poolTlsMigrationCandidate(legacy);
        const char *sourceUrl=poolTlsMigrationSource(candidate);
        const char *targetUrl=poolTlsMigrationTarget(candidate);
        CHECK(candidate==PoolTlsMigrationCandidate::KryptexUsTcp7048);
        CHECK(sourceUrl&&std::string(sourceUrl)=="stratum+tcp://prl-us.kryptex.network:7048");
        CHECK(targetUrl&&std::string(targetUrl)=="stratum+ssl://prl-us.kryptex.network:8048");
        CHECK(!poolTlsMigrationSource(PoolTlsMigrationCandidate::None)&&!poolTlsMigrationTarget(PoolTlsMigrationCandidate::None));
        for(const auto &other:{"prl-us.kryptex.network:7000","prl-us.kryptex.network.example:7048",
                              "prl-hk.kryptex.network:8048","prl-hk.kryptex.network.example:7048",
                              "PRL-HK.KRYPTEX.NETWORK:8048","PRL-HK.KRYPTEX.NETWORK.:7048",
                              "PRL-HK.KRYPTEX.NETWORK.example:7048",
                              "stratum+ssl://prl-hk.kryptex.network:7048","stratum+ssl://prl-us.kryptex.network:7048",
                              "kryptex-tls","kryptex-hk-tls"}){
            auto changed=legacy;
            changed.pools.insert(changed.pools.begin(),PoolEntry{});
            CHECK(parsePoolSpec(other,&changed.pools.front(),&error));
            CHECK(poolTlsMigrationCandidate(changed)==PoolTlsMigrationCandidate::None);
        }
        auto &source=legacy.pools.front();
        source.account="synthetic-account";
        source.compression="off";
        source.targetSemantics="final-adjusted-bound";
        auto explicitTcp=legacy;
        CHECK(parsePoolSpec("stratum+tcp://prl-us.kryptex.network:7048",&explicitTcp.pools.front(),&error));
        CHECK(poolTlsMigrationCandidate(explicitTcp)==candidate);
        PoolSecurityPreferences migration;
        migration.users[0]={PoolSecurityMode::StrictTls,targetUrl?targetUrl:"",{},false};
        PoolTlsRuntimePolicy resolved;
        CHECK(resolvePoolTlsRuntimePolicy(legacy,migration,true,true,&resolved,&error));
        CHECK(resolved.tls&&resolved.port==8048&&resolved.frozenUrl==migration.users[0].tlsUrl&&resolved.fallbackUrl.empty());
        CHECK(!resolvePoolTlsRuntimePolicy(legacy,migration,true,false,&resolved,&error)&&error.find("unavailable")!=error.npos);
        auto withDonation=legacy;withDonation.donation=true;
        CHECK(!resolvePoolTlsRuntimePolicy(withDonation,migration,true,true,&resolved,&error)&&error.find("--no-donation")!=error.npos);
        auto workerConfig=legacy;
        CHECK(applyFrozenPoolTlsEndpoint(resolved.frozenUrl,&workerConfig));
        const auto &workerPool=workerConfig.pools.front();
        CHECK(workerPool.tls&&workerPool.port==8048&&workerPool.preset=="kryptex"&&poolPresetSpeaksV2(workerPool.preset));
        CHECK(workerPool.network==source.network&&workerPool.targetSemantics==source.targetSemantics&&
              workerPool.compression==source.compression&&workerPool.account==source.account);
        CHECK(source.port==7048&&!source.tls&&poolTlsMigrationCandidate(legacy)==candidate);

        auto hongKong=legacy;
        CHECK(parsePoolSpec("stratum+tcp://prl-hk.kryptex.network:7048",&hongKong.pools.front(),&error));
        const auto hk=poolTlsMigrationCandidate(hongKong);
        CHECK(hk==PoolTlsMigrationCandidate::KryptexHkTcp7048);
        const auto hkSource=poolTlsMigrationSource(hk), hkTarget=poolTlsMigrationTarget(hk);
        CHECK(hkSource&&std::string(hkSource)=="stratum+tcp://prl-hk.kryptex.network:7048");
        CHECK(hkTarget&&std::string(hkTarget)=="stratum+ssl://prl-hk.kryptex.network:8048");
        CHECK(!resolvePoolTlsRuntimePolicy(hongKong,migration,true,true,&resolved,&error));
        migration.users[0].tlsUrl=hkTarget?hkTarget:"";
        CHECK(resolvePoolTlsRuntimePolicy(hongKong,migration,true,true,&resolved,&error));
        CHECK(resolved.tls&&resolved.host=="prl-hk.kryptex.network"&&resolved.port==8048&&resolved.fallbackUrl.empty());
        CHECK(!resolvePoolTlsRuntimePolicy(legacy,migration,true,true,&resolved,&error));

        const std::string mixedHost = "PRL-HK.Kryptex.NETWORK";
        CHECK(parsePoolSpec("stratum+tcp://" + mixedHost + ":7048", &hongKong.pools.front(), &error));
        auto &mixed = hongKong.pools.front();
        CHECK(mixed.host == mixedHost && mixed.preset == "kryptex" && mixed.policyKnown);
        CHECK(poolTlsMigrationCandidate(hongKong) == hk);
        mixed.account = "synthetic-account";
        mixed.compression = "off";
        mixed.targetSemantics = "final-adjusted-bound";
        CHECK(resolvePoolTlsRuntimePolicy(hongKong, migration, true, true, &resolved, &error));
        CHECK(resolved.frozenUrl == migration.users[0].tlsUrl && resolved.fallbackUrl.empty());

        auto mixedWorkerConfig = hongKong;
        CHECK(applyFrozenPoolTlsEndpoint(resolved.frozenUrl, &mixedWorkerConfig));
        const auto &mixedWorker = mixedWorkerConfig.pools.front();
        CHECK(mixedWorker.host == "prl-hk.kryptex.network" && mixedWorker.port == 8048 &&
              mixedWorker.tls && poolPresetSpeaksV2(mixedWorker.preset));
        CHECK(mixedWorker.network == mixed.network && mixedWorker.targetSemantics == mixed.targetSemantics &&
              mixedWorker.compression == mixed.compression && mixedWorker.account == mixed.account);
        CHECK(mixed.host == mixedHost && mixed.port == 7048 && !mixed.tls);

        for (const auto &[host, port] : {std::pair{"PRL-HK.KRYPTEX.NETWORK", 1234},
                                          std::pair{"OTHER.KRYPTEX.NETWORK", 7048},
                                          std::pair{"PEARL.F2POOL.COM", 5500}}) {
            ProductConfig custom;
            custom.pools.resize(1);
            auto &entry = custom.pools.front();
            CHECK(parsePoolSpec(std::string(host) + ":" + std::to_string(port), &entry, &error));
            CHECK(entry.host == host && entry.port == port && entry.preset.empty() && !entry.policyKnown);
            CHECK(poolTlsMigrationCandidate(custom) == PoolTlsMigrationCandidate::None);
        }
    }

    {
        const std::pair<const char *, const char *> regions[] = {
            {"kryptex-global-tls", "prl.kryptex.network"},
            {"kryptex-eu-tls", "prl-eu.kryptex.network"},
            {"kryptex-br-tls", "prl-br.kryptex.network"},
            {"kryptex-sg-tls", "prl-sg.kryptex.network"},
            {"kryptex-ru-tls", "prl-ru.kryptex.network"},
            {"kryptex-ae-tls", "prl-ae.kryptex.network"},
        };
        for (const auto &[alias, host] : regions) {
            PoolEntry preset;
            CHECK(parsePoolSpec(alias, &preset, &error) && preset.tls && preset.host == host &&
                  preset.port == 8048 && preset.policyKnown && preset.preset == "kryptex");
            const std::string source = std::string("stratum+tcp://") + host + ":7048";
            const std::string target = std::string("stratum+ssl://") + host + ":8048";
            ProductConfig regional;
            regional.donation = false;
            regional.pools.resize(1);
            CHECK(parsePoolSpec(source, &regional.pools.front(), &error));
            const auto candidate = poolTlsMigrationCandidate(regional);
            const auto *shownSource = poolTlsMigrationSource(candidate);
            const auto *shownTarget = poolTlsMigrationTarget(candidate);
            CHECK(shownSource && shownTarget && source == shownSource && target == shownTarget);
            PoolSecurityPreferences migration;
            migration.users[0] = {PoolSecurityMode::StrictTls, target, {}, false};
            PoolTlsRuntimePolicy resolved;
            CHECK(resolvePoolTlsRuntimePolicy(regional, migration, true, true, &resolved, &error) &&
                  resolved.frozenUrl == target && resolved.fallbackUrl.empty());
            regional.pools.front().port = 8048;
            CHECK(poolTlsMigrationCandidate(regional) == PoolTlsMigrationCandidate::None);
            regional.pools.front().port = 7048;
            regional.pools.front().host += ".invalid";
            CHECK(poolTlsMigrationCandidate(regional) == PoolTlsMigrationCandidate::None);
            regional.pools.front() = preset;
            CHECK(poolTlsMigrationCandidate(regional) == PoolTlsMigrationCandidate::None);
        }
    }

    {
        using Candidate = PoolTlsMigrationCandidate;
        ProductConfig legacy;
        legacy.donation = false;
        legacy.pools.resize(1);
        const std::string sourceUrl = "stratum+tcp://us2.pearl.herominers.com:1200";
        const std::string targetUrl = "stratum+ssl://us2.pearl.herominers.com:1200";
        for (const auto &spec : {std::string("herominers"), std::string("us2.pearl.herominers.com:1200"), sourceUrl}) {
            CHECK(parsePoolSpec(spec, &legacy.pools.front(), &error));
            CHECK(poolTlsMigrationCandidate(legacy) == Candidate::HeroMinersUsEastTcp1200);
        }
        const auto candidate = poolTlsMigrationCandidate(legacy);
        const auto *source = poolTlsMigrationSource(candidate);
        const auto *target = poolTlsMigrationTarget(candidate);
        CHECK(source && sourceUrl == source);
        CHECK(target && targetUrl == target);
        for (const auto *other : {"us2.pearl.herominers.com:1201", "us2.pearl.herominers.com.example:1200",
                                  "unlisted.pearl.herominers.com:1200", "herominers-tls"}) {
            auto otherFirst = legacy;
            otherFirst.pools.insert(otherFirst.pools.begin(), PoolEntry{});
            CHECK(parsePoolSpec(other, &otherFirst.pools.front(), &error));
            CHECK(poolTlsMigrationCandidate(otherFirst) == Candidate::None);
        }
        const std::string mixedHeroHost = "US2.Pearl.HeroMiners.COM";
        CHECK(parsePoolSpec(mixedHeroHost + ":1200", &legacy.pools.front(), &error));
        CHECK(legacy.pools.front().host == mixedHeroHost && legacy.pools.front().preset == "herominers");
        CHECK(poolTlsMigrationCandidate(legacy) == candidate);
        legacy.pools.front().targetSemantics = "final-adjusted-bound";
        legacy.pools.front().compression = "off";
        PoolSecurityPreferences migration;
        migration.users[0] = {PoolSecurityMode::StrictTls, targetUrl, {}, false};
        PoolTlsRuntimePolicy resolved;
        CHECK(resolvePoolTlsRuntimePolicy(legacy, migration, true, true, &resolved, &error));
        CHECK(resolved.tls && resolved.port == 1200 && resolved.frozenUrl == targetUrl && resolved.fallbackUrl.empty());
        auto worker = legacy;
        CHECK(applyFrozenPoolTlsEndpoint(resolved.frozenUrl, &worker));
        CHECK(worker.pools.front().tls && worker.pools.front().host == "us2.pearl.herominers.com" &&
              worker.pools.front().port == legacy.pools.front().port && worker.pools.front().preset == "herominers" &&
              worker.pools.front().targetSemantics == "final-adjusted-bound" && worker.pools.front().compression == "off");
        CHECK(!legacy.pools.front().tls);
    }

    {
        using Candidate = PoolTlsMigrationCandidate;
        struct Region { const char *alias; const char *host; Candidate candidate; };
        const Region regions[] = {
            {"herominers-de-tls", "de.pearl.herominers.com", Candidate::HeroMinersGermany},
            {"herominers-fr-tls", "fr.pearl.herominers.com", Candidate::HeroMinersFrance},
            {"herominers-fi-tls", "fi.pearl.herominers.com", Candidate::HeroMinersFinland},
            {"herominers-ru-tls", "ru.pearl.herominers.com", Candidate::HeroMinersRussia},
            {"herominers-us-west-tls", "us.pearl.herominers.com", Candidate::HeroMinersUsWest},
            {"herominers-us-south-tls", "us3.pearl.herominers.com", Candidate::HeroMinersUsSouth},
            {"herominers-br-tls", "br.pearl.herominers.com", Candidate::HeroMinersBrazil},
            {"herominers-hk-tls", "hk.pearl.herominers.com", Candidate::HeroMinersHongKong},
            {"herominers-jp-tls", "jp.pearl.herominers.com", Candidate::HeroMinersJapan},
            {"herominers-sg-tls", "sg.pearl.herominers.com", Candidate::HeroMinersSingapore},
        };
        for (const auto &region : regions) {
            const std::string endpoint = std::string(region.host) + ":1200";
            const std::string source = "stratum+tcp://" + endpoint;
            const std::string target = "stratum+ssl://" + endpoint;
            PoolEntry preset;
            CHECK(parsePoolSpec(region.alias, &preset, &error) && preset.tls && preset.host == region.host &&
                  preset.port == 1200 && preset.policyKnown && preset.preset == "herominers");
            ProductConfig regional;
            regional.donation = false;
            regional.pools.resize(1);
            CHECK(parsePoolSpec(source, &regional.pools.front(), &error));
            CHECK(poolTlsMigrationCandidate(regional) == region.candidate);
            const auto *shownSource = poolTlsMigrationSource(region.candidate);
            const auto *shownTarget = poolTlsMigrationTarget(region.candidate);
            CHECK(shownSource && shownTarget && source == shownSource && target == shownTarget);
            PoolSecurityPreferences migration;
            migration.users[0] = {PoolSecurityMode::StrictTls, target, {}, false};
            PoolTlsRuntimePolicy resolved;
            CHECK(resolvePoolTlsRuntimePolicy(regional, migration, true, true, &resolved, &error) &&
                  resolved.tls && resolved.frozenUrl == target && resolved.fallbackUrl.empty());
            CHECK(applyFrozenPoolTlsEndpoint(resolved.frozenUrl, &regional) &&
                  regional.pools.front().tls && regional.pools.front().preset == "herominers");
            CHECK(poolTlsMigrationCandidate(regional) == Candidate::None);
        }
    }

    // The early refusal must precede every scheduler clock, storage or run callback, even if miscalled internally.
    unsigned logs=0;FeeLoopDeps deps;deps.log=[&](const std::string &text){++logs;CHECK(text.find("refused")!=text.npos);};
    FeeSession fee(FeePolicy{},nullptr,FeeStateFile("unused-fixture-directory"),"synthetic-destination",deps);
    RunOptions options;options.poolTls=true;options.poolPlaintextFallbackUrl=fallback;
    CHECK(fee.runFeeWindow(options)==kRunPauseFault&&logs==1);
    CHECK(fee.windowsCompleted()==0&&fee.poolFailures()==0);
    // A fixture approval is an internal capability. No production socket or donation account is used here.
    {
        constexpr unsigned fixtureApprovedPort=10443;
        const DonationTlsCapability fixtureApproval{DonationTlsRoute::host(),fixtureApprovedPort};
        ProductConfig source;
        PoolEntry user;
        CHECK(parsePoolSpec("user-donation-tls-fixture.invalid:7048",&user,&error));
        source.pools={user};
        PoolSecurityPreferences separate;
        separate.donation.mode=PoolSecurityMode::StrictTls;
        separate.donation.tlsUrl=std::string("stratum+ssl://")+DonationTlsRoute::host()+":10443";
        PoolTlsRuntimePolicy resolved;
        CHECK(!resolvePoolTlsRuntimePolicy(source,separate,true,true,&resolved,&error));
        CHECK(!resolved.donationTls);
        CHECK(!resolvePoolTlsRuntimePolicy(source,separate,true,true,&resolved,&error,{},
            {"other-donor.invalid",fixtureApprovedPort}));
        CHECK(resolvePoolTlsRuntimePolicy(source,separate,true,true,&resolved,&error,{},fixtureApproval));
        CHECK(!resolved.tls&&resolved.donationTls&&resolved.donationTls->matches(DonationTlsRoute::host(),10443));
        const auto checkTarget = [&](bool donation, const ProductConfig &candidate, const PoolSecurityPreferences &prefs,
                                     DonationTlsCapability approval = qualifiedDonationTlsPeer) {
            return resolvePoolTlsCheckTarget(candidate, prefs, donation, true, approval);
        };
        const auto checkFailure = [](const PoolTlsCheckTarget &target, std::string_view reason) {
            return target.reason && target.reason == reason && !target.message.empty() &&
                target.endpoint.host.empty() && !target.endpoint.port && !target.endpoint.tls;
        };
        const auto fixedTarget = checkTarget(true, source, separate, fixtureApproval);
        CHECK(!fixedTarget.reason && fixedTarget.endpoint.host == DonationTlsRoute::host() &&
              fixedTarget.endpoint.port == fixtureApprovedPort && fixedTarget.endpoint.tls);
        CHECK(checkFailure(checkTarget(true, source, separate), "donation_unqualified"));
        CHECK(checkFailure(checkTarget(true, source, separate, {"other-donor.invalid", fixtureApprovedPort}),
                           "donation_unqualified"));
        CHECK(checkFailure(checkTarget(true, source, {}, fixtureApproval), "strict_donation_required"));
        CHECK(checkFailure(checkTarget(false, source, separate, fixtureApproval), "strict_tls_required"));
        CHECK(!resolvePoolTlsRuntimePolicy(source,separate,false,true,&resolved,&error,{},fixtureApproval));
        CHECK(!resolvePoolTlsRuntimePolicy(source,separate,true,false,&resolved,&error,{},fixtureApproval));
        auto disabled=source; disabled.donation=false;
        CHECK(!resolvePoolTlsRuntimePolicy(disabled,separate,true,true,&resolved,&error,{},fixtureApproval));
        CHECK(checkFailure(checkTarget(true, disabled, separate, fixtureApproval), "donation_disabled"));
        CHECK(!resolvePoolTlsRuntimePolicy(source,{},true,true,&resolved,&error,separate.donation.tlsUrl));
        for(const std::string &url:std::vector<std::string>{"stratum+ssl://user-donation-tls-fixture.invalid:10443",
                                    std::string("stratum+ssl://")+DonationTlsRoute::host()+":10444"}){
            auto invalid=separate; invalid.donation.tlsUrl=url;
            CHECK(!resolvePoolTlsRuntimePolicy(source,invalid,true,true,&resolved,&error,{},fixtureApproval));
            CHECK(checkFailure(checkTarget(true, source, invalid, fixtureApproval), "policy"));
        }
        auto preferDonation=separate;
        preferDonation.donation.mode=PoolSecurityMode::PreferTls;
        CHECK(!resolvePoolTlsRuntimePolicy(source,preferDonation,true,true,&resolved,&error,{},fixtureApproval));
        CHECK(checkFailure(checkTarget(true, source, preferDonation, fixtureApproval), "policy"));
        separate.users[0].mode=PoolSecurityMode::PreferTls;
        separate.users[0].tlsUrl="stratum+ssl://user-donation-tls-fixture.invalid:8048";
        separate.users[0].plaintextUrl="stratum+tcp://user-donation-tls-fixture.invalid:7048";
        separate.users[0].plaintextConsent=true;
        CHECK(resolvePoolTlsRuntimePolicy(source,separate,true,true,&resolved,&error,{},fixtureApproval));
        CHECK(resolved.tls&&resolved.port==8048&&resolved.fallbackUrl==separate.users[0].plaintextUrl&&
            resolved.donationTls&&resolved.donationTls->port()==fixtureApprovedPort);
        const auto independent = checkTarget(true, source, separate, fixtureApproval);
        CHECK(!independent.reason && independent.endpoint.host == DonationTlsRoute::host() &&
              independent.endpoint.port == fixtureApprovedPort && independent.endpoint.tls);
        CHECK(checkFailure(checkTarget(false, source, separate, fixtureApproval), "strict_tls_required"));
        auto strictUser = separate;
        strictUser.users[0].mode = PoolSecurityMode::StrictTls;
        strictUser.users[0].plaintextConsent = false;
        const auto userCheck = checkTarget(false, source, strictUser, fixtureApproval);
        CHECK(!userCheck.reason && userCheck.endpoint.host == source.pools[0].host &&
              userCheck.endpoint.port == 8048 && userCheck.endpoint.tls);
        const auto combined=workerArgs({},seed,9000,7,resolved.frozenUrl,resolved.fallbackUrl,separate.donation.tlsUrl);
        CHECK(std::count(combined.begin(),combined.end(),"--worker-donation-tls")==1);
        CHECK(std::count(combined.begin(),combined.end(),"--no-donation")==0);
        const auto ordinary=workerArgs({"--password","--worker-donation-tls"},seed,9000);
        CHECK(ordinary.size()>2&&ordinary[0]=="--password"&&ordinary[1]=="--worker-donation-tls");
        CHECK(std::count(ordinary.begin(),ordinary.end(),"--worker-donation-tls")==1);
        auto worker=source;
        CHECK(!applyFrozenPoolTlsEndpoint(resolved.frozenUrl,&worker,resolved.fallbackUrl));
        CHECK(applyFrozenPoolTlsEndpoint(resolved.frozenUrl,&worker,resolved.fallbackUrl,true));
        PoolSecurityPreferences savedWorker;
        savedWorker.donation=separate.donation;
        CHECK(!resolvePoolTlsRuntimePolicy(worker,{},true,true,&resolved,&error,separate.donation.tlsUrl,fixtureApproval));
        CHECK(resolvePoolTlsRuntimePolicy(worker,savedWorker,true,true,&resolved,&error,separate.donation.tlsUrl,fixtureApproval));
        CHECK(resolved.donationTls&&resolved.donationTls->port()==fixtureApprovedPort);
        CHECK(!resolvePoolTlsRuntimePolicy(worker,savedWorker,true,true,&resolved,&error,
            std::string("stratum+ssl://")+DonationTlsRoute::host()+":10444",fixtureApproval));
        CHECK(!resolvePoolTlsRuntimePolicy(disabled,savedWorker,true,true,&resolved,&error,separate.donation.tlsUrl,fixtureApproval));
    }
    return finishTests("pool_tls_runtime_policy");
}
