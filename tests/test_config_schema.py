"""config-v1 / stats-v1 schema files: well-formed, the example conforms to config-v1, the C++ parser's accepted keys equal the
schema's properties, and the stats schema covers every member the C++ writer emits. A small structural validator is used
(no third-party jsonschema dependency)."""
import json
import os
import re
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def load(rel):
    with open(os.path.join(ROOT, rel), encoding='utf8') as f:
        return json.load(f)


def validate(value, schema, root, path='$'):
    """Returns a list of problems. Supports the subset the product schemas use."""
    problems = []
    if 'not' in schema and not validate(value, schema['not'], root, path):
        problems.append('%s: forbidden schema matched' % path)
    if '$ref' in schema:
        ref = root
        for part in schema['$ref'].lstrip('#/').split('/'):
            ref = ref[part]
        return validate(value, ref, root, path)
    if 'const' in schema and value != schema['const']:
        problems.append('%s: expected %r' % (path, schema['const']))
    if 'enum' in schema and value not in schema['enum']:
        problems.append('%s: %r not in %r' % (path, value, schema['enum']))
    if 'if' in schema:
        branch = 'then' if not validate(value, schema['if'], root, path) else 'else'
        problems += validate(value, schema.get(branch, {}), root, path)
    for child in schema.get('allOf', []):
        problems += validate(value, child, root, path)
    if 'anyOf' in schema and not any(not validate(value, child, root, path) for child in schema['anyOf']):
        problems.append('%s: no anyOf branch matched' % path)
    if 'oneOf' in schema:
        ok = sum(1 for s in schema['oneOf'] if not validate(value, s, root, path))
        if ok != 1:
            problems.append('%s: matches %d of oneOf' % (path, ok))
        return problems
    t = schema.get('type')
    types = t if isinstance(t, list) else ([t] if t else [])
    pytypes = {'object': dict, 'array': list, 'string': str, 'boolean': bool, 'null': type(None),
               'number': (int, float), 'integer': int}
    if types:
        good = False
        for x in types:
            if isinstance(value, bool) and x in ('number', 'integer'):
                continue
            if isinstance(value, pytypes[x]):
                good = True
        if not good:
            problems.append('%s: type %s expected, got %s' % (path, types, type(value).__name__))
            return problems
    if isinstance(value, str) and 'pattern' in schema and not re.search(schema['pattern'], value):
        problems.append('%s: does not match %s' % (path, schema['pattern']))
    if isinstance(value, str):
        if len(value) < schema.get('minLength', 0) or len(value) > schema.get('maxLength', len(value)):
            problems.append('%s: invalid string length' % path)
    if isinstance(value, (int, float)) and not isinstance(value, bool):
        if 'minimum' in schema and value < schema['minimum']:
            problems.append('%s: below minimum' % path)
        if 'maximum' in schema and value > schema['maximum']:
            problems.append('%s: above maximum' % path)
        if 'multipleOf' in schema and value % schema['multipleOf']:
            problems.append('%s: is not a multiple of %s' % (path, schema['multipleOf']))
    if isinstance(value, list):
        if 'minItems' in schema and len(value) < schema['minItems']:
            problems.append('%s: too few items' % path)
        if 'maxItems' in schema and len(value) > schema['maxItems']:
            problems.append('%s: too many items' % path)
        if 'contains' in schema and all(validate(item, schema['contains'], root, path) for item in value):
            problems.append('%s: no matching array item' % path)
        if 'items' in schema:
            for i, item in enumerate(value):
                problems += validate(item, schema['items'], root, '%s[%d]' % (path, i))
    if isinstance(value, dict):
        props = schema.get('properties', {})
        for key in schema.get('required', []):
            if key not in value:
                problems.append('%s: missing required %s' % (path, key))
        ap = schema.get('additionalProperties', True)
        for key, item in value.items():
            if key in props:
                problems += validate(item, props[key], root, '%s.%s' % (path, key))
            elif ap is False:
                problems.append('%s: unknown key %s' % (path, key))
            elif isinstance(ap, dict):
                problems += validate(item, ap, root, '%s.%s' % (path, key))
    return problems


class ConfigSchemaTests(unittest.TestCase):
    def test_example_conforms_and_uses_placeholders(self):
        schema = load('config/config-v1.schema.json')
        for name in ('config.example.json', 'config.tls.example.json'):
            with self.subTest(example=name):
                example = load('config/' + name)
                self.assertEqual(validate(example, schema, schema), [])
                self.assertEqual(example['schema_version'], 1)
                self.assertIn('REPLACE', example['wallet'])
                self.assertIsNone(re.search(r'prl1[a-z0-9]{20,}', json.dumps(example)))
        secure = load('config/config.tls.example.json')
        self.assertEqual(secure['pools'], ['kryptex-tls'])
        self.assertIs(secure['donation'], False)

    def test_schema_rejects_what_the_parser_rejects(self):
        schema = load('config/config-v1.schema.json')
        bad = [
            {},                                                 # no schema_version
            {'schema_version': 2},                              # unsupported version
            {'schema_version': 1, 'walet': 'x'},                # unknown key
            {'schema_version': 1, 'api': {'bind': '0.0.0.0'}},  # not loopback
            {'schema_version': 1, 'api': {'port': 0}},
            {'schema_version': 1, 'pools': []},
            {'schema_version': 1, 'pools': [{'url': 'kryptex', 'network': 'testnet'}]},
            {'schema_version': 1, 'log': {'max_files': 0}},
            {'schema_version': 1, 'shutdown': {'drain_seconds': 601}},
            {'schema_version': 1, 'worker': 'bad worker'},
            {'schema_version': 1, 'devices': [99]},
        ]
        for doc in bad:
            with self.subTest(doc=doc):
                self.assertNotEqual(validate(doc, schema, schema), [])

    def test_every_config_key_is_documented_by_the_schema(self):
        # the C++ parser's accepted keys (src/product/config.h) must equal the schema's properties
        with open(os.path.join(ROOT, 'src', 'product', 'config.h'), encoding='utf8') as f:
            text = f.read()
        top = re.search(r'onlyKeys\(root, "the config", \{([^}]*)\}', text).group(1)
        schema = load('config/config-v1.schema.json')
        self.assertEqual(set(re.findall(r'"([a-z_]+)"', top)), set(schema['properties']))
        for section in ('api', 'log', 'shutdown'):
            m = re.search(r'onlyKeys\(\*?\w+, "%s", \{([^}]*)\}' % section, text)
            self.assertIsNotNone(m, section)
            self.assertEqual(set(re.findall(r'"([a-z_]+)"', m.group(1))), set(schema['properties'][section]['properties']), section)
        m = re.search(r'onlyKeys\(p, "a pool entry", \{([^}]*)\}', text)
        pool_obj = [s for s in schema['properties']['pools']['items']['oneOf'] if s.get('type') == 'object'][0]
        self.assertEqual(set(re.findall(r'"([a-z_]+)"', m.group(1))), set(pool_obj['properties']))


class UiPreferencesSchemaTests(unittest.TestCase):
    def test_donation_link_is_an_optional_boolean(self):
        schema = load('config/ui-preferences-v2.schema.json')
        legacy = {'schema_version': 2}
        self.assertIs(schema['properties']['show_donation_link']['default'], False)
        self.assertEqual(validate(legacy, schema, schema), [])
        for value in (True, False):
            self.assertEqual(validate({**legacy, 'show_donation_link': value}, schema, schema), [])
        for value in (1, 'true', None):
            self.assertTrue(validate({**legacy, 'show_donation_link': value}, schema, schema))


class RuntimePreferencesSchemaTests(unittest.TestCase):
    def test_defaults_boundaries_and_writer_keys(self):
        schema = load('config/runtime-preferences-v1.schema.json')
        self.assertEqual(validate({'schema_version': 1}, schema, schema), [])
        for number in (0, 1, 345, 1000):
            self.assertEqual(validate({'schema_version': 1, 'work_wait_ms': number, 'history_enabled': False}, schema, schema), [])
        self.assertIs(schema['properties']['economic_mode_requested']['default'], False)
        self.assertIs(schema['properties']['public_tickers_requested']['default'], False)
        self.assertIs(schema['properties']['public_reward_requested']['default'], False)
        self.assertIs(schema['properties']['public_market_cloudflare_doh']['default'], False)
        for field in ('public_quote_refresh_seconds', 'public_hour_refresh_seconds'):
            self.assertEqual(schema['properties'][field]['default'], 60)
            for seconds in (1, 37, 60, 86400):
                self.assertEqual(validate({'schema_version': 1, field: seconds}, schema, schema), [])
            for invalid in (0, -1, 86401, 1.2, True, '60', None):
                self.assertTrue(validate({'schema_version': 1, field: invalid}, schema, schema))
        for field, low, default, high in (
            ('public_market_max_attempts', 1, 3, 5),
            ('public_market_max_observation_age_seconds', 1, 120, 86400),
            ('public_reward_refresh_seconds', 60, 300, 86400),
            ('public_reward_max_observation_age_seconds', 1, 120, 86400),
            ('economic_market_refresh_seconds', 60, 3600, 86400),
            ('economic_market_lookback_minutes', 1, 480, 719),
        ):
            self.assertEqual(schema['properties'][field]['default'], default)
            for valid in (low, default, high):
                self.assertEqual(validate({'schema_version': 1, field: valid}, schema, schema), [])
            for invalid in (low - 1, high + 1, 60.5, True, '60', None):
                self.assertTrue(validate({'schema_version': 1, field: invalid}, schema, schema))
        for requested in (True, False):
            self.assertEqual(validate({'schema_version': 1, 'economic_mode_requested': requested}, schema, schema), [])
            self.assertEqual(validate({'schema_version': 1, 'public_tickers_requested': requested}, schema, schema), [])
            self.assertEqual(validate({'schema_version': 1, 'public_reward_requested': requested}, schema, schema), [])
            self.assertEqual(validate({'schema_version': 1, 'public_market_cloudflare_doh': requested}, schema, schema), [])
        for bad in ({}, {'schema_version': 2}, {'schema_version': 1, 'work_wait_ms': -1},
                    {'schema_version': 1, 'work_wait_ms': 1001}, {'schema_version': 1, 'work_wait_ms': True},
                    {'schema_version': 1, 'economic_mode_requested': 0},
                    {'schema_version': 1, 'public_tickers_requested': 'on'},
                    {'schema_version': 1, 'public_reward_requested': 1},
                    {'schema_version': 1, 'public_market_cloudflare_doh': 'cloudflare-doh'},
                    {'schema_version': 1, 'public_market_cloudflare_doh': 1},
                    {'schema_version': 1, 'history_enabled': 1}, {'schema_version': 1, 'wallet': 'synthetic'}):
            self.assertTrue(validate(bad, schema, schema))
        with open(os.path.join(ROOT, 'src', 'product', 'runtime_preferences.h'), encoding='utf8') as stream:
            writer = stream.read().split('inline std::string runtimePreferencesJson', 1)[1].split('inline bool parseRuntimePreferences', 1)[0]
        self.assertEqual(set(re.findall(r'\\"([a-z_]+)\\":', writer)), set(schema['properties']))


class PoolSecurityPreferencesSchemaTests(unittest.TestCase):
    def test_independent_scope_strict_urls_and_consent(self):
        schema = load('config/pool-security-preferences-v1.schema.json')
        empty = dict(mode='unchanged', tls_url='', plaintext_url='', plaintext_consent=False)
        selected = dict(mode='prefer_tls', tls_url='stratum+ssl://pool-fixture.test:8048', plaintext_url='stratum+tcp://pool-fixture.test:7048', plaintext_consent=True)
        value = dict(schema_version=1, user_pools=[empty], donation=empty)
        self.assertEqual(validate(value, schema, schema), [])
        self.assertEqual(validate({**value, 'user_pools': [selected] * 8}, schema, schema), [])
        self.assertEqual(validate({**value, 'donation': selected}, schema, schema), [])  # declaration, never endpoint capability
        for bad in ({}, {**value, 'schema_version': 9}, {**value, 'user_pools': []}, {**value, 'user_pools': [empty] * 9}, {**value, 'wallet': 'fixture'},
                    {**value, 'donation': {**selected, 'mode': 'strict_tls'}}, {**value, 'user_pools': [{**empty, 'mode': 'strict_tls'}]},
                    {**value, 'user_pools': [{**selected, 'plaintext_url': ''}]}, {**value, 'user_pools': [{**selected, 'plaintext_consent': 1}]}):
            self.assertTrue(validate(bad, schema, schema))
        for url in ('stratum+ssl://pool.test:0', 'stratum+ssl://pool.test:65536', 'stratum+ssl://pool.test:01', 'stratum+ssl://user@pool.test:1',
                    'stratum+ssl://127.0.0.1:1', 'stratum+ssl://[::1]:1', 'stratum+ssl://pool.test:1/path', 'stratum+ssl://pool.test:1\n',
                    'stratum+ssl://Pool.test:1', 'stratum+ssl://' + 'x' * 64 + '.test:1'):
            self.assertTrue(validate({**value, 'user_pools': [{**selected, 'tls_url': url}]}, schema, schema), url)
        for port in (1, 9999, 10000, 59999, 60000, 64999, 65000, 65499, 65500, 65529, 65530, 65535):
            self.assertEqual(validate({**value, 'user_pools': [{**selected, 'tls_url': f'stratum+ssl://pool.test:{port}'}]}, schema, schema), [])


class GamePreferencesSchemaTests(unittest.TestCase):
    def test_private_target_mode_and_bounds(self):
        schema = load('config/game-preferences-v1.schema.json')
        value = dict(schema_version=1, mode='off', target_executable='', target_scope='windows_session_image',
                     poll_ms=500, exit_debounce_ms=2000, maximum_detection_age_ms=2000)
        self.assertEqual(validate(value, schema, schema), [])
        for mode in ('off', 'pause', 'coexist'):
            for scope in ('windows_session_image', 'linux_native_uid_image'):
                self.assertEqual(validate({**value, 'mode': mode, 'target_scope': scope, 'target_executable': 'fixture-game.exe'}, schema, schema), [])
        for key, item in (('schema_version', 2), ('mode', 'pause'), ('mode', 'unsupported'), ('target_scope', 'auto'),
                          ('poll_ms', 99), ('poll_ms', 10001), ('exit_debounce_ms', -1), ('exit_debounce_ms', 30001),
                          ('maximum_detection_age_ms', 99), ('maximum_detection_age_ms', 30001), ('poll_ms', True),
                          ('target_executable', '.'), ('target_executable', '..'), ('target_executable', '../fixture'),
                          ('target_executable', 'fixture\n'), ('target_executable', 'fixture*.exe'),
                          ('target_executable', 'x' * 129), ('target_executable', '\u6e38\u620f'), ('wallet', 'fixture')):
            with self.subTest(key=key, value=item):
                self.assertTrue(validate({**value, key: item}, schema, schema))
        for key in value:
            self.assertTrue(validate({k: v for k, v in value.items() if k != key}, schema, schema))
        self.assertEqual(validate({**value, 'poll_ms': 10000, 'exit_debounce_ms': 0, 'maximum_detection_age_ms': 30000,
                                   'target_executable': 'x' * 128}, schema, schema), [])
        with open(os.path.join(ROOT, 'src', 'product', 'game_preferences.h'), encoding='utf8') as stream:
            writer = stream.read().split('inline std::string gamePreferencesJson', 1)[1].split('inline bool parseGamePreferences', 1)[0]
        self.assertEqual(set(re.findall(r'\\"([a-z_]+)\\":', writer)), set(schema['properties']))
        self.assertEqual(set(schema['required']), set(schema['properties']))


class LanguagePreferencesSchemaTests(unittest.TestCase):
    def test_independent_complete_requests_and_native_ids(self):
        schema = load('config/language-preferences-v1.schema.json')
        props = schema['properties']
        value = {key: spec.get('default', spec.get('const')) for key, spec in props.items()}
        self.assertEqual(validate(value, schema, schema), [])
        for language in props['language']['enum']:
            for locale in props['formatting_locale']['enum']:
                self.assertEqual(validate({**value, 'language': language, 'formatting_locale': locale}, schema, schema), [])
        for key, item in (('schema_version', 2), ('language', 'en-US'), ('language', 'EN'), ('formatting_locale', 'ar@currency=USD'),
                          ('digits', 'arabic'), ('text_order', 'auto'), ('direction', 'unknown'), ('ambiguous_cells', 0),
                          ('emoji_cells', 3), ('ambiguous_cells', True), ('grouping', 1), ('currency', 'USD')):
            self.assertTrue(validate({**value, key: item}, schema, schema))
        for key in value:
            self.assertTrue(validate({k: v for k, v in value.items() if k != key}, schema, schema))
        with open(os.path.join(ROOT, 'src/product/language_preferences.h'), encoding='utf8') as stream:
            writer = stream.read().split('inline std::string languagePreferencesJson', 1)[1].split('inline bool parseLanguagePreferences', 1)[0]
        self.assertEqual(set(re.findall(r'\\"([a-z_]+)\\":', writer)), set(props))
        self.assertEqual(set(schema['required']), set(props))
        with open(os.path.join(ROOT, 'src/product/presentation_locales.h'), encoding='utf8') as stream:
            ids = re.findall(r'\{"([A-Za-z-]+)","[A-Za-z_]+"\}', stream.read())
        self.assertEqual(ids, props['formatting_locale']['enum'])
        self.assertEqual(ids[:16], props['language']['enum'])


class ManualMarketSchemaTests(unittest.TestCase):
    def test_disabled_example_shape_and_native_keys(self):
        schema = load('config/manual-market-preferences.schema.json')
        example = load('config/manual-market-preferences.example.json')
        self.assertEqual(validate(example, schema, schema), [])
        self.assertFalse(example['enabled'])
        self.assertFalse(example['fx_enabled'])
        self.assertEqual(example['prl_usdt'], '')
        self.assertEqual(example['usdt_usd'], '')
        self.assertEqual(example['prl_as_of_utc'], 0)
        self.assertEqual(example['fx_as_of_utc'], 0)
        self.assertEqual(example['confirmed_utc'], 0)
        for key, value in (('schema_version', 2), ('asset', 'synthetic-other-asset'), ('token_quote', 'USD'),
                           ('fx_base', 'USD'), ('fx_quote', 'USDT'), ('prl_usdt', 2.5), ('usdt_usd', '1e3'),
                           ('enabled', 1), ('validity_seconds', 0), ('max_fx_skew_seconds', 3601),
                           ('prl_as_of_utc', -1), ('wallet', 'synthetic')):
            with self.subTest(key=key):
                self.assertTrue(validate({**example, key: value}, schema, schema))
        with open(os.path.join(ROOT, 'src', 'product', 'manual_market_preferences.h'), encoding='utf8') as stream:
            native = stream.read()
        writer = native.split('inline std::string manualMarketJson', 1)[1].split('inline bool parseManualMarket', 1)[0]
        parser = re.search(r'const char \*keys\[\] = \{([^}]+)\}', native).group(1)
        self.assertEqual(set(re.findall(r'\\"([a-z_]+)\\":', writer)), set(schema['properties']))
        self.assertEqual(set(re.findall(r'"([a-z_]+)"', parser)), set(schema['properties']))
        self.assertEqual(set(schema['required']), set(schema['properties']))


class ElectricityPreferencesSchemaTests(unittest.TestCase):
    def test_disabled_defaults_boundaries_and_native_keys(self):
        schema = load('config/electricity-preferences.schema.json')
        example = load('config/electricity-preferences.example.json')
        self.assertEqual(validate(example, schema, schema), [])
        self.assertFalse(example['collect_energy'])
        self.assertFalse(example['tariff_enabled'])
        self.assertFalse(example['exclusions_acknowledged'])
        for key in ('country', 'region', 'supplier', 'product', 'version', 'currency', 'rate_per_kwh'):
            self.assertEqual(example[key], '')
        for key, value in (('schema_version', 2), ('rule_model', 'shared_progressive'), ('measurement_basis', 'whole_meter'),
                           ('collect_energy', 1), ('show_energy', 0), ('rate_per_kwh', 0.5), ('rate_per_kwh', '1e2'),
                           ('clock', 'named_iana'), ('record_interval_ms', 100), ('maximum_gap_ms', 60001),
                           ('country', 'bad\x1b[2J'), ('tax_rule', 'synthetic'), ('currency', 'USDT')):
            with self.subTest(key=key):
                self.assertTrue(validate({**example, key: value}, schema, schema))
        with open(os.path.join(ROOT, 'src', 'product', 'electricity_preferences.h'), encoding='utf8') as stream:
            native = stream.read()
        writer = native.split('inline std::string electricityPreferencesJson', 1)[1].split('inline bool parseElectricityPreferences', 1)[0]
        parser = re.search(r'const char \*keys\[\]\s*=\s*\{([^}]+)\}', native).group(1)
        self.assertEqual(set(re.findall(r'\\"([a-z_]+)\\":', writer)), set(schema['properties']))
        self.assertEqual(set(re.findall(r'"([a-z_]+)"', parser)), set(schema['required']))
        self.assertEqual(set(schema['properties']) - set(schema['required']), {'session_tariff_key'})
        selected = {**example, 'session_tariff_key': 'declared-day-night', 'rule_model': 'saved_unit_price_plan',
                    'exclusions_acknowledged': True, 'confirmed_utc': 1}
        self.assertEqual(validate(selected, schema, schema), [])
        for changed in ({'session_tariff_key': ' '}, {'tariff_enabled': True},
                        {'exclusions_acknowledged': False}, {'confirmed_utc': 0}, {'rule_model': 'flat_energy_only'}):
            self.assertTrue(validate({**selected, **changed}, schema, schema))


class TariffDeclarationSchemaTests(unittest.TestCase):
    def test_separate_tou_tier_registers(self):
        schema = load('config/tariff-declaration.schema.json')
        value = load('config/tariff-declaration.example.json')
        value["schema_version"] = 21
        plan = value["plan"]
        rate = plan["revisions"][0]
        period = rate["calendar"][0]
        plan["tier_registers"] = ["peak", "off_peak"]
        rate["base_tier_register"] = "off_peak"
        period["tier_register"] = "peak"
        value["opening"]["tier_register_kwh"] = {"off_peak": "0", "peak": "0"}
        self.assertEqual(validate(value, schema, schema), [])
        for obj, key in ((plan, "tier_registers"), (rate, "base_tier_register"),
                         (period, "tier_register"), (value["opening"], "tier_register_kwh")):
            with self.subTest(missing=key):
                old = obj.pop(key)
                self.assertTrue(validate(value, schema, schema))
                obj[key] = old
        for obj, key, invalid in ((value, "schema_version", 1), (plan, "tiers", "all_units"),
                                  (rate, "time_mode", "constant"), (period, "tier_register", "peak.day"),
                                  (plan, "tier_registers", ["only_one"]),
                                  (value["opening"], "tier_register_kwh", {"peak": "-1", "off_peak": "0"})):
            with self.subTest(key=key):
                old, obj[key] = obj[key], invalid
                self.assertTrue(validate(value, schema, schema))
                obj[key] = old
        legacy = load('config/tariff-declaration.example.json')
        old_plan = legacy["plan"]
        old_rate = old_plan["revisions"][0]
        for obj, key, extra in ((old_plan, "tier_registers", plan["tier_registers"]),
                                (old_rate, "base_tier_register", rate["base_tier_register"]),
                                (old_rate["calendar"][0], "tier_register", period["tier_register"]),
                                (legacy["opening"], "tier_register_kwh", value["opening"]["tier_register_kwh"])):
            with self.subTest(legacy_field=key):
                obj[key] = extra
                self.assertTrue(validate(legacy, schema, schema))
                del obj[key]

    def test_independent_demand_reset_requires_v20_and_opening(self):
        schema = load('config/tariff-declaration.schema.json')
        value = load('config/tariff-declaration.example.json')
        value["schema_version"] = 20
        value["demand_reset_policy"] = dict(monthly_day=15, clock=dict(kind="utc", fixed_offset_seconds=0))
        value["demand_charge"] = dict(window_minutes=30, offset_minutes=0, published_utc_ms=0, rate_per_kw="5")
        value["opening"].update(peak_demand_kw="0", demand_billing=dict(
            imported_kwh="0", posted_subtotal="0", time_database_version="explicit-fixed-clock"))
        self.assertEqual(validate(value, schema, schema), [])
        for change in (
                lambda item: item.update(schema_version=9),
                lambda item: item.pop("demand_reset_policy"),
                lambda item: item.pop("demand_charge"),
                lambda item: item["opening"].pop("demand_billing"),
                lambda item: item["opening"]["demand_billing"].update(posted_subtotal="-1"),
                lambda item: item["opening"]["demand_billing"].update(time_database_version="2026e"),
                lambda item: item["demand_reset_policy"].update(monthly_day=32)):
            bad = json.loads(json.dumps(value))
            change(bad)
            self.assertTrue(validate(bad, schema, schema))

    def test_monthly_reset_pairs_only_with_v2(self):
        schema = load('config/tariff-declaration.schema.json')
        example = load('config/tariff-declaration.example.json')
        example['schema_version'] = 2
        example['reset_policy'] = {'monthly_day': 31, 'clock': {'kind': 'fixed_standard', 'fixed_offset_seconds': -12600}}
        self.assertEqual(validate(example, schema, schema), [])
        for path, value in (
                (('schema_version',), 1), (('schema_version',), True), (('schema_version',), 3),
                (('reset_policy',), 'explicit_cycle_only'), (('reset_policy', 'monthly_day'), 0),
                (('reset_policy', 'monthly_day'), 32), (('reset_policy', 'monthly_day'), True),
                (('reset_policy', 'rollover'), 'true'), (('reset_policy', 'clock', 'kind'), 'named_iana'),
                (('acknowledged',), False)):
            with self.subTest(path=path, value=value):
                bad = json.loads(json.dumps(example))
                target = bad
                for key in path[:-1]:
                    target = target[key]
                target[path[-1]] = value
                self.assertTrue(validate(bad, schema, schema))

    def test_cycle_day_fee_allocation_pairs_only_with_v3(self):
        schema = load('config/tariff-declaration.schema.json')
        example = load('config/tariff-declaration.example.json')
        example.update(schema_version=3, reset_policy={
            'monthly_day': 31, 'clock': {'kind': 'fixed_standard', 'fixed_offset_seconds': -12600},
            'daily_fee_allocation': 'prorate_by_cycle_minutes',
        })
        self.assertEqual(validate(example, schema, schema), [])
        for value in (None, 'whole_day', True, 0):
            bad = {**example, 'reset_policy': {**example['reset_policy'], 'daily_fee_allocation': value}}
            self.assertTrue(validate(bad, schema, schema))
        for version in (1, 2):
            self.assertTrue(validate({**example, 'schema_version': version}, schema, schema))

    def test_half_hour_rounding_and_named_clock_versions(self):
        schema = load('config/tariff-declaration.schema.json')
        example = load('config/tariff-declaration.example.json')
        plan, opening = example['plan'], example['opening']
        plan.update(rounding='meter_import_half_hour_kwh_half_even_2', tiers='none')
        plan['revisions'][0]['bands'] = []
        self.assertEqual(validate(example, schema, schema), [])
        for field, value in [('rounding', 'anything_else'), ('tiers', 'progressive')]:
            bad = {**example, 'plan': {**plan, field: value}}
            self.assertTrue(validate(bad, schema, schema))
        for field in ('cycle_begin_utc_ms', 'cycle_end_utc_ms', 'through_utc_ms'):
            bad = {**example, 'opening': {**opening, field: opening[field] + 1}}
            self.assertTrue(validate(bad, schema, schema))

        named = {'kind': 'named_iana', 'zone': 'Europe/London', 'time_database_version': '2026e'}
        named_rate = {**example, 'schema_version': 4, 'plan': {**plan, 'clock': named},
                      'opening': {**opening, 'time_database_version': '2026e'}}
        self.assertEqual(validate(named_rate, schema, schema), [])
        self.assertTrue(validate({**named_rate, 'schema_version': 1}, schema, schema))
        self.assertTrue(validate({**named_rate, 'opening': opening}, schema, schema))
        self.assertTrue(validate({**example, 'schema_version': 4}, schema, schema))
        for fee in ({}, {'daily_fee_allocation': 'prorate_by_cycle_minutes'}):
            named_reset = {**example, 'schema_version': 4,
                           'reset_policy': {'monthly_day': 1, 'clock': named, **fee}}
            self.assertEqual(validate(named_reset, schema, schema), [])
            self.assertTrue(validate({**named_reset, 'schema_version': 3 if fee else 2}, schema, schema))
            self.assertTrue(validate({**named_reset, 'reset_policy': {'monthly_day': 1}}, schema, schema))

    def test_annual_reset_is_explicit_and_versioned(self):
        schema = load('config/tariff-declaration.schema.json')
        example = load('config/tariff-declaration.example.json')
        reset = {'annual_month': 2, 'annual_day': 29,
                 'clock': {'kind': 'utc', 'fixed_offset_seconds': 0}}
        annual = {**example, 'schema_version': 5, 'reset_policy': reset}
        self.assertEqual(validate(annual, schema, schema), [])
        for version in (1, 2, 3, 4):
            self.assertTrue(validate({**annual, 'schema_version': version}, schema, schema))
        for edits in ({'annual_month': 13}, {'annual_month': False}, {'annual_day': 0},
                      {'monthly_day': 31}, {'daily_fee_allocation': 'whole_day'}):
            self.assertTrue(validate({**annual, 'reset_policy': {**reset, **edits}}, schema, schema))
        named = {'kind': 'named_iana', 'zone': 'Europe/London', 'time_database_version': '2026e'}
        prorated = {**reset, 'clock': named, 'daily_fee_allocation': 'prorate_by_cycle_minutes'}
        self.assertEqual(validate({**annual, 'reset_policy': prorated}, schema, schema), [])
        self.assertTrue(validate({**annual, 'reset_policy': 'explicit_cycle_only'}, schema, schema))

    def test_bimonthly_reset_pairs_with_v6_and_monthly_all_units_rates(self):
        schema = load('config/tariff-declaration.schema.json')
        example = load('config/tariff-declaration.example.json')
        clock = {'kind': 'utc', 'fixed_offset_seconds': 0}
        reset = {'bimonthly_start_month': 2, 'bimonthly_day': 31, 'clock': clock}
        example.update(schema_version=6, reset_policy=reset)
        plan = example['plan']
        plan.update(tiers='all_units')
        revision = plan['revisions'][0]
        revision.update(time_mode='constant', calendar=[], charge_per_civil_day='0')
        self.assertEqual(validate(example, schema, schema), [])
        for version in (1, 2, 3, 4, 5):
            self.assertTrue(validate({**example, 'schema_version': version}, schema, schema))
        for change in ({'bimonthly_start_month': 0}, {'bimonthly_start_month': 3},
                       {'bimonthly_start_month': True}, {'bimonthly_day': 32},
                       {'daily_fee_allocation': 'prorate_by_cycle_minutes'}):
            self.assertTrue(validate({**example, 'reset_policy': {**reset, **change}}, schema, schema))
        for change in ({'tiers': 'progressive'}, {'rounding': 'meter_import_half_hour_kwh_half_even_2'},
                       {'revisions': [revision, revision]}):
            self.assertTrue(validate({**example, 'plan': {**plan, **change}}, schema, schema))
        for change in ({'time_mode': 'calendar'}, {'charge_per_civil_day': '1'}, {'bands': []}):
            bad = {**plan, 'revisions': [{**revision, **change}]}
            self.assertTrue(validate({**example, 'plan': bad}, schema, schema))

    def test_v7_seasonal_allowance_uses_two_derived_progressive_bands(self):
        schema = load('config/tariff-declaration.schema.json')
        example = load('config/tariff-declaration.example.json')
        example['schema_version'] = 7
        rule = {'published_utc_ms': 1800000000000,
                'seasons': [{'start_month': 1, 'start_day': 1, 'kwh_per_day': '2'}]}
        example['seasonal_allowance'] = rule
        plan = example['plan']
        revision = plan['revisions'][0]
        for band in revision['bands']:
            band['through_kwh'] = None
        self.assertEqual(validate(example, schema, schema), [])
        for policy in ({'monthly_day': 1, 'clock': plan['clock']},
                       {'annual_month': 2, 'annual_day': 28, 'clock': plan['clock']}):
            self.assertEqual(validate({**example, 'reset_policy': policy}, schema, schema), [])
        for version in range(1, 7):
            self.assertTrue(validate({**example, 'schema_version': version}, schema, schema))
        missing = {key: value for key, value in example.items() if key != 'seasonal_allowance'}
        self.assertTrue(validate(missing, schema, schema))
        for bad_rule in ({**rule, 'seasons': []},
                         {**rule, 'seasons': [{'start_month': 1, 'start_day': 1, 'kwh_per_day': '-1'}]}):
            self.assertTrue(validate({**example, 'seasonal_allowance': bad_rule}, schema, schema))
        for edits in ({'tiers': 'all_units'}, {'rounding': 'meter_import_half_hour_kwh_half_even_2'}):
            self.assertTrue(validate({**example, 'plan': {**plan, **edits}}, schema, schema))
        fixed = {**revision, 'bands': [{**revision['bands'][0], 'through_kwh': '80'}, revision['bands'][1]]}
        self.assertTrue(validate({**example, 'plan': {**plan, 'revisions': [fixed]}}, schema, schema))

    def test_component_multiplier_is_versioned_and_required_on_time_rows(self):
        schema = load('config/tariff-declaration.schema.json')
        example = load('config/tariff-declaration.example.json')
        example['schema_version'] = 8
        row = example['plan']['revisions'][0]
        self.assertTrue(validate(example, schema, schema))
        row['component_multiplier'] = {'rate_per_kwh': '2', 'base_multiplier': '1'}
        self.assertTrue(validate(example, schema, schema))
        row['calendar'][0]['multiplier'] = '2'
        self.assertEqual(validate(example, schema, schema), [])
        self.assertTrue(validate({**example, 'schema_version': 1}, schema, schema))
        row['calendar'][0]['multiplier'] = '-1'
        self.assertTrue(validate(example, schema, schema))

    def test_demand_charge_requires_v9_and_an_explicit_opening_peak(self):
        schema = load('config/tariff-declaration.schema.json')
        example = load('config/tariff-declaration.example.json')
        example['schema_version'] = 9
        self.assertTrue(validate(example, schema, schema))
        example['demand_charge'] = dict(window_minutes=15, offset_minutes=0, published_utc_ms=0, rate_per_kw='5')
        self.assertTrue(validate(example, schema, schema))
        example['opening']['peak_demand_kw'] = '0'
        self.assertEqual(validate(example, schema, schema), [])
        self.assertTrue(validate({**example, 'schema_version': 1}, schema, schema))
        example['demand_charge']['window_minutes'] = 7
        self.assertTrue(validate(example, schema, schema))

    def test_demand_ratchet_needs_v10_monthly_reset_and_prior_peaks(self):
        schema = load('config/tariff-declaration.schema.json')
        example = load('config/tariff-declaration.example.json')
        example.update(schema_version=10, reset_policy={'monthly_day': 1, 'clock': example['plan']['clock']})
        example['demand_charge'] = dict(window_minutes=15, offset_minutes=0, published_utc_ms=0, rate_per_kw='5')
        example['opening']['peak_demand_kw'] = '0'
        self.assertTrue(validate(example, schema, schema))
        example['demand_charge']['ratchet'] = {'lookback_months': 1, 'fraction': '0.8'}
        self.assertTrue(validate(example, schema, schema))
        example['opening']['demand_history'] = [{'cycle_end_utc_ms': 1, 'peak_kw': '20'}]
        self.assertEqual(validate(example, schema, schema), [])
        self.assertTrue(validate({**example, 'schema_version': 9}, schema, schema))
        self.assertTrue(validate({**example, 'reset_policy': 'explicit_cycle_only'}, schema, schema))
        example['demand_charge']['ratchet']['fraction'] = '1.1'
        self.assertTrue(validate(example, schema, schema))

    def test_demand_eligibility_requires_v17_and_an_explicit_nonempty_calendar(self):
        schema = load('config/tariff-declaration.schema.json')
        example = load('config/tariff-declaration.example.json')
        example['schema_version'] = 17
        example['demand_charge'] = dict(window_minutes=15, offset_minutes=0, published_utc_ms=0,
                                        rate_per_kw='5', eligible_periods=[])
        example['opening']['peak_demand_kw'] = '0'
        self.assertTrue(validate(example, schema, schema))
        periods = example['demand_charge']['eligible_periods']
        periods.append(dict(begin_minute=960, end_minute=1260, weekday_mask=31,
                            month_mask=4095, date=None, eligible=True))
        self.assertEqual(validate(example, schema, schema), [])
        self.assertTrue(validate({**example, 'schema_version': 9}, schema, schema))
        periods[0]['weekday_mask'] = 0
        self.assertTrue(validate(example, schema, schema))

    def test_concurrent_demand_requires_version_18_and_corresponding_tables(self):
        schema = load('config/tariff-declaration.schema.json')
        example = load('config/tariff-declaration.example.json')
        example['schema_version'] = 18
        rule = dict(window_minutes=15, offset_minutes=0, published_utc_ms=0, rate_per_kw='5')
        example['demand_charges'] = [dict(key='facility', rule=rule), dict(key='daytime', rule=dict(rule))]
        example['opening']['demand_peaks'] = [dict(key='facility', peak='0'), dict(key='daytime', peak='0')]
        self.assertEqual(validate(example, schema, schema), [])
        self.assertTrue(validate({**example, 'schema_version': 17}, schema, schema))
        self.assertTrue(validate({**example, 'demand_charge': rule}, schema, schema))
        one = {'demand_charges': example['demand_charges'][:1]}
        self.assertTrue(validate({**example, **one}, schema, schema))
        example['opening']['demand_peaks'][0]['history'] = [dict(cycle_end_utc_ms=1, peak_kw='0')]
        self.assertTrue(validate(example, schema, schema))
        example['demand_charges'][0]['rule']['ratchet'] = dict(lookback_months=1, fraction='0.5')
        self.assertTrue(validate(example, schema, schema))
        example['reset_policy'] = dict(monthly_day=1, clock=dict(kind='utc', fixed_offset_seconds=0))
        self.assertEqual(validate(example, schema, schema), [])
        apparent = example['demand_charges'][1]['rule']
        apparent['rate_per_kva'] = apparent.pop('rate_per_kw')
        self.assertTrue(validate(example, schema, schema))
        apparent['power_factor_va_places'] = None
        self.assertEqual(validate(example, schema, schema), [])

    def test_contracted_capacity_requires_v19_and_a_positive_capacity(self):
        schema = load('config/tariff-declaration.schema.json')
        example = load('config/tariff-declaration.example.json')
        example['schema_version'] = 19
        contract = dict(capacity='0.5', rate_per_unit='2')
        rule = dict(window_minutes=15, offset_minutes=0, published_utc_ms=0, rate_per_kw='4',
                    contracted_capacity=contract)
        example['demand_charge'] = rule
        example['opening']['peak_demand_kw'] = '0'
        self.assertEqual(validate(example, schema, schema), [])
        self.assertTrue(validate({**example, 'schema_version': 9}, schema, schema))
        contract['capacity'] = '0'
        self.assertTrue(validate(example, schema, schema))
        contract['capacity'] = '10'
        contract['rate_per_unit'] = '-2'
        self.assertTrue(validate(example, schema, schema))
        contract['rate_per_unit'] = '0'
        self.assertEqual(validate(example, schema, schema), [])
        example.pop('demand_charge')
        example['opening'].pop('peak_demand_kw')
        example['demand_charges'] = [dict(key='facility', rule=rule),
                                     dict(key='plain', rule=dict(window_minutes=15, offset_minutes=0,
                                                                 published_utc_ms=0, rate_per_kw='1'))]
        example['opening']['demand_peaks'] = [dict(key='facility', peak='0'), dict(key='plain', peak='0')]
        self.assertEqual(validate(example, schema, schema), [])
        self.assertTrue(validate({**example, 'schema_version': 18}, schema, schema))
        rule.pop('contracted_capacity')
        self.assertTrue(validate(example, schema, schema))

    def test_apparent_demand_uses_v11_and_unit_specific_fields(self):
        schema = load('config/tariff-declaration.schema.json')
        example = load('config/tariff-declaration.example.json')
        example['schema_version'] = 11
        example['demand_charge'] = dict(window_minutes=15, offset_minutes=0, published_utc_ms=0,
                                        rate_per_kva='5', power_factor_va_places=None)
        example['opening']['peak_demand_kva'] = '0'
        self.assertEqual(validate(example, schema, schema), [])
        self.assertTrue(validate({**example, 'schema_version': 9}, schema, schema))
        example['demand_charge']['power_factor_va_places'] = 18
        self.assertEqual(validate(example, schema, schema), [])
        example['demand_charge']['power_factor_va_places'] = 19
        self.assertTrue(validate(example, schema, schema))
        example['demand_charge']['power_factor_va_places'] = 6
        example['opening']['peak_demand_kw'] = '0'
        self.assertTrue(validate(example, schema, schema))
        example['opening'].pop('peak_demand_kw')
        example['demand_charge']['ratchet'] = dict(lookback_months=1, fraction='0.8')
        example['opening']['demand_history'] = [{'cycle_end_utc_ms': 1, 'peak_kva': '20'}]
        self.assertTrue(validate(example, schema, schema))
        example['reset_policy'] = {'monthly_day': 1, 'clock': example['plan']['clock']}
        self.assertEqual(validate(example, schema, schema), [])
        example['opening']['demand_history'][0]['peak_kw'] = '20'
        self.assertTrue(validate(example, schema, schema))

    def test_export_payment_requires_v12_and_a_separate_opening_quantity(self):
        schema = load('config/tariff-declaration.schema.json')
        example = load('config/tariff-declaration.example.json')
        example['schema_version'] = 12
        self.assertTrue(validate(example, schema, schema))
        example['plan']['export_payment'] = {'rate_per_kwh': '1', 'published_utc_ms': 0}
        self.assertTrue(validate(example, schema, schema))
        example['opening']['exported_kwh'] = '0'
        self.assertTrue(validate(example, schema, schema))
        example['opening']['accrued_export_payment'] = '0'
        self.assertEqual(validate(example, schema, schema), [])
        self.assertTrue(validate({**example, 'schema_version': 1}, schema, schema))
        example['demand_charge'] = {'rate_per_kw': '5', 'window_minutes': 15, 'offset_minutes': 0, 'published_utc_ms': 0}
        self.assertTrue(validate(example, schema, schema))
        example['opening']['peak_demand_kw'] = '0'
        self.assertEqual(validate(example, schema, schema), [])
        example['demand_charge']['rate_per_kva'] = '5'
        self.assertTrue(validate(example, schema, schema))
        example.pop('demand_charge')
        example['opening'].pop('peak_demand_kw')
        example['plan']['export_payment']['rate_per_kwh'] = '-1'
        self.assertTrue(validate(example, schema, schema))

    def test_scheduled_export_payment_requires_v14_and_signed_rate_intervals(self):
        schema = load('config/tariff-declaration.schema.json')
        example = load('config/tariff-declaration.example.json')
        example['schema_version'] = 14
        example['opening'].update(exported_kwh='1', accrued_export_payment='-1')
        rate = {'begin_utc_ms': 0, 'end_utc_ms': 3600000, 'published_utc_ms': 0, 'rate_per_kwh': '-1'}
        export = {'dynamic': [rate]}
        example['plan']['export_payment'] = export
        self.assertEqual(validate(example, schema, schema), [])
        self.assertTrue(validate({**example, 'schema_version': 12}, schema, schema))
        rate['multiplier'] = '1'
        self.assertTrue(validate(example, schema, schema))
        rate.pop('multiplier')
        export['dynamic'] = []
        self.assertTrue(validate(example, schema, schema))
        example['plan']['export_payment'] = {'rate_per_kwh': '1', 'published_utc_ms': 0}
        self.assertTrue(validate(example, schema, schema))
        self.assertTrue(validate({**example, 'schema_version': 12}, schema, schema))

    def test_restricted_credit_requires_v13_and_a_strict_credit_record(self):
        schema = load('config/tariff-declaration.schema.json')
        example = load('config/tariff-declaration.example.json')
        example['schema_version'] = 13
        self.assertTrue(validate(example, schema, schema))
        lot = {'expires_utc_ms': 1800086400001, 'amount': '0.01'}
        example['restricted_credit'] = {'accrued_import_subtotal': '-0.1', 'lots': [lot]}
        self.assertEqual(validate(example, schema, schema), [])
        self.assertTrue(validate({**example, 'schema_version': 1}, schema, schema))
        for value in ('0', '-1', 1):
            lot['amount'] = value
            self.assertTrue(validate(example, schema, schema))
        lot['amount'] = '1'
        lot['expires_utc_ms'] = 253402300800000
        self.assertTrue(validate(example, schema, schema))
        lot['expires_utc_ms'] = 1800086400001
        example['restricted_credit']['lots'] *= 17
        self.assertTrue(validate(example, schema, schema))
        example['restricted_credit']['lots'] = []
        self.assertEqual(validate(example, schema, schema), [])
        example['plan']['export_payment'] = {'rate_per_kwh': '1', 'published_utc_ms': 0}
        self.assertTrue(validate(example, schema, schema))

    def test_ordered_tax_periods_require_v15_and_explicit_opening_bases(self):
        schema = load('config/tariff-declaration.schema.json')
        example = load('config/tariff-declaration.example.json')
        example['schema_version'] = 15
        plan, opening = example['plan'], example['opening']
        self.assertTrue(validate(example, schema, schema))
        plan['subtotal_multiplier'] = '1'
        vat = dict(key='vat', kind='fraction', rate='0.1', components=['energy'], included_in=[], prior_taxes=['excise'])
        plan['tax_periods'] = [dict(begin_utc_ms=1800000000000, end_utc_ms=1800086400000, published_utc_ms=0,
            rules=[dict(key='excise', kind='imported_kwh', rate='1', included=False), vat])]
        self.assertTrue(validate(example, schema, schema))
        opening['tax_bases'] = dict(energy='0', daily_fee='0', cycle_fee='0', demand='0', billed_kwh='0')
        self.assertEqual(validate(example, schema, schema), [])
        self.assertTrue(validate({**example, 'schema_version': 1}, schema, schema))
        plan['subtotal_multiplier'] = '1.1'
        self.assertTrue(validate(example, schema, schema))
        plan['subtotal_multiplier'] = '1'
        vat['components'].append('future_rule')
        self.assertTrue(validate(example, schema, schema))
        vat['components'].pop()
        plan['export_payment'] = dict(rate_per_kwh='1', published_utc_ms=0)
        self.assertTrue(validate(example, schema, schema))
        opening.update(exported_kwh='0', accrued_export_payment='0')
        self.assertEqual(validate(example, schema, schema), [])

        example['schema_version'] = 16
        self.assertTrue(validate(example, schema, schema))
        plan['tax_allocation'] = 'service_and_cycle_close'
        opening['tax_segments'] = []
        self.assertTrue(validate(example, schema, schema))
        del opening['tax_bases']
        self.assertEqual(validate(example, schema, schema), [])
        opening['tax_segments'] = [dict(begin_utc_ms=0, imported_kwh='1', energy='-2', daily_fee='0',
                                        cycle_fee='0', billed_kwh='0')]
        self.assertEqual(validate(example, schema, schema), [])
        opening['tax_segments'][0]['demand'] = '0'
        self.assertTrue(validate(example, schema, schema))

    def test_example_and_strict_nested_contract(self):
        schema = load('config/tariff-declaration.schema.json')
        example = load('config/tariff-declaration.example.json')
        self.assertEqual(validate(example, schema, schema), [])
        self.assertIn('SYNTHETIC', example['source_reference'])
        self.assertEqual(example['opening']['origin'], 'declared_forecast')
        self.assertEqual(example['plan']['tiers'], 'progressive')
        self.assertEqual(example['plan']['revisions'][0]['time_mode'], 'calendar')
        for path, value in ((('schema_version',), 2), (('acknowledged',), False),
                            (('plan', 'currency'), 'USDT'), (('plan', 'cycle_charge'), 0.2),
                            (('plan', 'cycle_charge'), '1e2'), (('opening', 'basis'), 'gpu_board'),
                            (('opening', 'origin'), 'observed_telemetry'), (('reset_policy',), 'monthly_auto')):
            bad = json.loads(json.dumps(example))
            target = bad
            for key in path[:-1]:
                target = target[key]
            target[path[-1]] = value
            self.assertTrue(validate(bad, schema, schema))
        # Unknown nested rule families must never silently become a simpler declared tariff.
        bad = json.loads(json.dumps(example))
        bad['plan']['revisions'][0]['demand_charge'] = '0'
        self.assertTrue(validate(bad, schema, schema))
        for name, definition in schema['$defs'].items():
            if definition.get('type') == 'object':
                self.assertFalse(definition['additionalProperties'])
                optional = {
                    'annualReset': {'daily_fee_allocation'},
                    'revision': {'component_multiplier', 'base_tier_register'},
                    'calendar': {'multiplier', 'tier_register'},
                    'dynamic': {'multiplier'},
                    'plan': {'export_payment', 'tax_periods', 'tax_allocation', 'tier_registers'},
                    'opening': {'peak_demand_kw', 'peak_demand_kva', 'demand_history', 'demand_peaks', 'exported_kwh',
                                'accrued_export_payment', 'tax_bases', 'tax_segments', 'demand_billing', 'tier_register_kwh'},
                    'demandCharge': {'ratchet', 'rate_per_kw', 'rate_per_kva', 'power_factor_va_places',
                                     'eligible_periods', 'contracted_capacity'},
                    'demandHistoryRow': {'peak_kw', 'peak_kva'},
                    'namedDemandOpening': {'history'},
                }.get(name, set())
                self.assertEqual(set(definition['required']), set(definition['properties']) - optional)


class DiagnosticSchemaTests(unittest.TestCase):
    def test_closed_selected_groups_and_no_private_inputs(self):
        schema = load('config/diagnostics-v1.schema.json')
        value = dict(schema='canaryminer-diagnostics-v1', scope='build-only', selection=dict(build=False),
                     excluded=['identity', 'configuration', 'runtime', 'network', 'logs', 'financial', 'game_activity'],
                     qualification='build facts only; not runtime, hardware or release qualification')
        build = dict(platform='linux', architecture='host-only', compiler='gcc', version='1.0.3')
        self.assertEqual(validate(value, schema, schema), [])
        selected = {**value, 'selection': dict(build=True), 'build': build}
        self.assertEqual(validate(selected, schema, schema), [])
        self.assertEqual(validate({**selected, 'build': {**build, 'version': None}}, schema, schema), [])
        for bad in ({}, {**value, 'build': build}, {**value, 'selection': dict(build=True)},
                    {**value, 'wallet': 'synthetic'}, {**value, 'selection': dict(build=1)},
                    {**value, 'excluded': []}, {**value, 'scope': 'runtime'},
                    {**selected, 'build': {**build, 'hostname': 'synthetic'}},
                    {**selected, 'build': {**build, 'platform': 'synthetic'}}):
            self.assertTrue(validate(bad, schema, schema))
        for version in ('1.2', '01.2.3', '1.2.3-private', '1.2.3\n', '1000.0.0'):
            self.assertTrue(validate({**selected, 'build': {**build, 'version': version}}, schema, schema))


class StatsSchemaTests(unittest.TestCase):
    def test_transport_is_optional_and_has_closed_display_values(self):
        schema = load('config/stats-v1.schema.json')
        pool = schema['properties']['pool']
        self.assertNotIn('transport', pool['required'])
        transport = pool['properties']['transport']
        donation = schema['properties']['donation']
        self.assertNotIn('transport', donation['required'])
        donation_transport = donation['properties']['transport']
        for state, error, port, age in [('unknown', 'none', 0, None), ('verified_tls', 'none', 8048, 25),
                                       ('plaintext', 'none', 7048, 0), ('mixed', 'none', 0, 4999),
                                       ('disconnected', 'verification', 0, 5)]:
            self.assertEqual(validate(dict(state=state, error=error, port=port, age_ms=age), transport, schema), [])
            self.assertEqual(validate(dict(state=state, error=error, port=port, age_ms=age), donation_transport, schema), [])
        for document in [dict(state='verified_tls', error='PRIVATE-error', port=8048, age_ms=0),
                         dict(state='unknown-extension', error='none', port=0, age_ms=0),
                         dict(state='verified_tls', error='none', port=8048, age_ms=5000)]:
            self.assertTrue(validate(document, transport, schema))
            self.assertTrue(validate(document, donation_transport, schema))

    def test_schema_covers_the_writer(self):
        schema = load('config/stats-v1.schema.json')
        with open(os.path.join(ROOT, 'src', 'product', 'stats.h'), encoding='utf8') as f:
            text = f.read()
        members = set(re.findall(r'\\"([a-z_0-9]+)\\":', text))
        self.assertGreater(len(members), 30)
        schema_text = json.dumps(schema)
        missing = sorted(m for m in members if '"%s"' % m not in schema_text)
        self.assertEqual(missing, [])
        self.assertEqual(schema['properties']['schema']['const'], 'canaryminer-stats-v1')
        self.assertNotIn('wallet', schema['properties'])
        self.assertNotIn('worker', schema['properties'])


if __name__ == '__main__':
    unittest.main()
