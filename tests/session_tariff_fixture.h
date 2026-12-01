#pragma once
// At 08:00 UTC on 2027-01-15 the synthetic unit price changes from -1 to 3.
inline constexpr char sessionTariffFixture[] = R"({
  "schema_version":1,"country":"fixture","source_reference":"test","acknowledged":true,
  "confirmed_utc":1799999900,"reset_policy":"explicit_cycle_only",
  "plan":{"key":"day-night","territory":"fixture","supplier":"fixture","product":"two-rate","currency":"GBP",
    "clock":{"kind":"utc","fixed_offset_seconds":0},"tiers":"none","rounding":"final_display_only",
    "cycle_charge":"0","minimum_cycle_subtotal":null,"subtotal_multiplier":"1",
    "revisions":[{"key":"revision","begin_utc_ms":1799999940000,"end_utc_ms":1800000060000,
      "published_utc_ms":1799999900000,"time_mode":"calendar","base_rate_per_kwh":"-1",
      "charge_per_civil_day":"0","calendar":[{"key":"day","begin_minute":480,"end_minute":960,
      "weekday_mask":127,"month_mask":4095,"priority":1,"date":null,"published_utc_ms":1799999900000,
      "rate_per_kwh":"3"}],"dynamic":[],"bands":[]}]},
  "opening":{"key":"start","scope":"meter","adapter":"declared","basis":"whole_meter_import","origin":"declared_forecast",
    "cycle_begin_utc_ms":1799999940000,"cycle_end_utc_ms":1800000060000,"through_utc_ms":1799999940000,
    "imported_kwh":"0","accrued_subtotal":"0","time_database_version":"explicit-fixed-clock"}
})";
