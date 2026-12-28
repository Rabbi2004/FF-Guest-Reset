// Live weather + solar astronomy for the Rajshahi cinematic startup screen.
//
// Time is always resolved in Asia/Dhaka (UTC+6, no DST).  Sunrise / sunset and
// the solar position are computed from Rajshahi's coordinates with a NOAA
// approximation so the sky follows the real season, not a hard-coded clock.
// Weather comes from the Open-Meteo public API (no key); results are cached to
// disk so an offline launch still shows the last known conditions, falling back
// to a month-based climate model when nothing is cached.
#pragma once

#include <string>

namespace ffg {

enum class SkyKind { Clear, PartlyCloudy, Overcast, Fog, Drizzle, Rain, Thunderstorm };

struct WeatherSnapshot {
    bool valid = false;        // filled from live API or disk cache
    bool from_cache = false;   // true when restored from cache (offline)
    double fetched_at = 0;     // unix epoch seconds of the observation
    double temp_c = 26.0;
    double humidity = 70.0;    // percent
    double visibility_m = 10000.0;
    double cloud_cover = 30.0; // percent
    int weather_code = 1;      // WMO code
    SkyKind kind = SkyKind::PartlyCloudy;
    std::string label = "Partly cloudy";
};

struct SolarInfo {
    double sunrise_hour = 6.0;   // civil hours in Asia/Dhaka
    double sunset_hour = 18.0;
    double elevation_deg = 0.0;  // solar elevation right now
    double azimuth_deg = 180.0;
    double day_fraction = 0.0;   // 0..1 progress from sunrise to sunset
    bool day = false;
};

// Rajshahi, Bangladesh (Padma river bank).
inline constexpr double kRajshahiLat = 24.3745;
inline constexpr double kRajshahiLon = 88.6042;

// QA / debug overrides for screenshot verification (inert unless set):
//   FFGR_FORCE_HOUR       fractional Asia/Dhaka civil hour 0..24
//   FFGR_FORCE_MONTH      civil month 1..12 (season + solar declination)
//   FFGR_FORCE_DAY        civil day-of-month 1..31
//   FFGR_FORCE_WMO_CODE   synthesize a live observation from this WMO code
//   FFGR_FORCE_SEASONAL   1 => use the month-based climate model (expired cache)
// The clock overrides feed dhaka_now(); the weather overrides make
// weather_snapshot() bypass the cache and the network entirely.

// Current civil date/time in Asia/Dhaka.  hour is fractional 0..24.
void dhaka_now(int& year, int& month, int& day, double& hour);

// Solar geometry for a civil date + fractional local hour at Rajshahi.
SolarInfo solar_info(int year, int month, int day, double local_hour);

SkyKind sky_kind_for_code(int wmo);
const char* sky_label(SkyKind k);

// Month-based climate model used when no cache and no network are available.
WeatherSnapshot seasonal_default(int month, double hour);

// Thread-safe live service.  snapshot() never blocks on the network: it returns
// the cache / climate model until a background refresh completes.
WeatherSnapshot weather_snapshot();
void weather_start_refresh();                 // spawn a background fetch if idle
void weather_maybe_refresh(double min_age_sec);
std::string weather_source_text();            // "Live" / "Cached" / "Offline model"

// Blocking fetch (worker threads + unit tests).  Returns false on any failure.
bool fetch_weather_now(WeatherSnapshot& out);

}  // namespace ffg
