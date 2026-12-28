#include "core/weather.h"

#include <windows.h>
#include <winhttp.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <thread>

#include "core/config.h"
#include "core/json.h"

namespace ffg {

namespace {

constexpr double kRad = 3.14159265358979323846 / 180.0;
constexpr double kDhakaOffsetHours = 6.0;  // Asia/Dhaka, no DST.
constexpr double kStdMeridian = 90.0;      // 15 * UTC+6

int day_of_year(int y, int m, int d) {
    static const int cum[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    int n = cum[m - 1] + d;
    if (m > 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) ++n;
    return n;
}

double clampd(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }

// ---------------------------------------------------------------------------
// QA / debug overrides (screenshot verification of the splash).
//
// These environment variables force the Dhaka clock and the weather observation
// so specific scenarios (winter fog at dawn, monsoon thunderstorm at midday,
// clear summer night, expired-cache fallback) can be reproduced on demand.  They
// are inert unless set, so shipping builds behave normally.
//   FFGR_FORCE_HOUR       fractional civil hour 0..24 (Asia/Dhaka)
//   FFGR_FORCE_MONTH      civil month 1..12 (drives season + solar declination)
//   FFGR_FORCE_DAY        civil day-of-month 1..31
//   FFGR_FORCE_WMO_CODE   synthesize a live observation from this WMO code
//   FFGR_FORCE_SEASONAL   1 => use the month-based climate model (expired cache)
// ---------------------------------------------------------------------------
bool env_present(const char* name, char (&buf)[64]) {
    buf[0] = '\0';
    return GetEnvironmentVariableA(name, buf, sizeof(buf)) > 0 && buf[0] != '\0';
}

bool env_double(const char* name, double& out) {
    char buf[64];
    if (!env_present(name, buf)) return false;
    char* end = nullptr;
    const double v = std::strtod(buf, &end);
    if (end == buf) return false;
    out = v;
    return true;
}

bool env_int(const char* name, int& out) {
    double d = 0.0;
    if (!env_double(name, d)) return false;
    out = static_cast<int>(d);
    return true;
}

bool env_flag(const char* name) {
    char buf[64];
    if (!env_present(name, buf)) return false;
    return buf[0] != '0';  // any non-empty, non-"0" value enables the flag
}

// True when a forced weather path is active (bypasses cache + network entirely).
bool qa_weather_forced() {
    int code = 0;
    return env_int("FFGR_FORCE_WMO_CODE", code) || env_flag("FFGR_FORCE_SEASONAL");
}

// A plausible synthetic observation for a WMO code, used by FFGR_FORCE_WMO_CODE.
double epoch_now();  // defined in the live-service section below
WeatherSnapshot forced_observation(int code) {
    WeatherSnapshot s;
    s.valid = true;
    s.from_cache = false;
    s.fetched_at = epoch_now();
    s.weather_code = code;
    s.kind = sky_kind_for_code(code);
    s.label = sky_label(s.kind);
    switch (s.kind) {
        case SkyKind::Fog: s.temp_c = 16.0; s.humidity = 94.0; s.visibility_m = 900.0; s.cloud_cover = 55.0; break;
        case SkyKind::Thunderstorm: s.temp_c = 28.0; s.humidity = 91.0; s.visibility_m = 3500.0; s.cloud_cover = 96.0; break;
        case SkyKind::Rain: s.temp_c = 27.0; s.humidity = 88.0; s.visibility_m = 5000.0; s.cloud_cover = 88.0; break;
        case SkyKind::Drizzle: s.temp_c = 25.0; s.humidity = 85.0; s.visibility_m = 6000.0; s.cloud_cover = 78.0; break;
        case SkyKind::Overcast: s.temp_c = 26.0; s.humidity = 75.0; s.visibility_m = 9000.0; s.cloud_cover = 92.0; break;
        case SkyKind::PartlyCloudy: s.temp_c = 28.0; s.humidity = 68.0; s.visibility_m = 12000.0; s.cloud_cover = 40.0; break;
        case SkyKind::Clear: s.temp_c = 24.0; s.humidity = 60.0; s.visibility_m = 16000.0; s.cloud_cover = 4.0; break;
    }
    return s;
}

// ---------------------------------------------------------------------------
// Live service state
// ---------------------------------------------------------------------------
std::mutex g_mtx;
WeatherSnapshot g_snap;
bool g_loaded = false;
std::atomic<bool> g_fetching{false};
double g_last_fetch = 0;  // epoch seconds of last successful/attempted refresh

double epoch_now() {
    return static_cast<double>(std::time(nullptr));
}

std::filesystem::path cache_path() { return app_data_dir() / "weather_cache.json"; }

void save_cache(const WeatherSnapshot& s) {
    Json j = Json::object();
    j.set("fetched_at", s.fetched_at);
    j.set("temp_c", s.temp_c);
    j.set("humidity", s.humidity);
    j.set("visibility_m", s.visibility_m);
    j.set("cloud_cover", s.cloud_cover);
    j.set("weather_code", static_cast<int64_t>(s.weather_code));
    std::error_code ec;
    std::filesystem::create_directories(cache_path().parent_path(), ec);
    std::ofstream out(cache_path(), std::ios::trunc);
    if (out) out << j.dump(0);
}

bool load_cache(WeatherSnapshot& out) {
    std::ifstream in(cache_path());
    if (!in) return false;
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto j = Json::parse(text);
    if (!j || !j->is_object()) return false;
    double at = j->get_int("fetched_at", 0) ? static_cast<double>(j->get_int("fetched_at")) : 0.0;
    if (at <= 0.0) return false;
    // Stale cache (> 24 h) is not trusted; fall through to the climate model.
    if (epoch_now() - at > 24.0 * 3600.0) return false;
    out.valid = true;
    out.from_cache = true;
    out.fetched_at = at;
    out.temp_c = static_cast<double>(j->find("temp_c") ? j->find("temp_c")->as_double(26.0) : 26.0);
    out.humidity = static_cast<double>(j->find("humidity") ? j->find("humidity")->as_double(70.0) : 70.0);
    out.visibility_m =
        static_cast<double>(j->find("visibility_m") ? j->find("visibility_m")->as_double(10000.0) : 10000.0);
    out.cloud_cover =
        static_cast<double>(j->find("cloud_cover") ? j->find("cloud_cover")->as_double(30.0) : 30.0);
    out.weather_code = static_cast<int>(j->get_int("weather_code", 1));
    out.kind = sky_kind_for_code(out.weather_code);
    out.label = sky_label(out.kind);
    return true;
}

}  // namespace

// ============================================================================
// Time & solar astronomy
// ============================================================================
void dhaka_now(int& year, int& month, int& day, double& hour) {
    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    FILETIME ft{};
    SystemTimeToFileTime(&utc, &ft);
    ULARGE_INTEGER u{};
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    u.QuadPart += static_cast<uint64_t>(kDhakaOffsetHours * 3600.0 * 10000000.0);
    ft.dwLowDateTime = u.LowPart;
    ft.dwHighDateTime = u.HighPart;
    SYSTEMTIME loc{};
    FileTimeToSystemTime(&ft, &loc);
    year = loc.wYear;
    month = loc.wMonth;
    day = loc.wDay;
    hour = loc.wHour + loc.wMinute / 60.0 + loc.wSecond / 3600.0;

    // QA overrides (inert unless the environment variables are set).
    double fh = 0.0;
    if (env_double("FFGR_FORCE_HOUR", fh)) hour = clampd(fh, 0.0, 23.9999);
    int fm = 0;
    if (env_int("FFGR_FORCE_MONTH", fm) && fm >= 1 && fm <= 12) month = fm;
    int fd = 0;
    if (env_int("FFGR_FORCE_DAY", fd) && fd >= 1 && fd <= 31) day = fd;
}

SolarInfo solar_info(int year, int month, int day, double local_hour) {
    const int n = day_of_year(year, month, day);
    const double decl = 23.44 * std::sin(2.0 * 3.14159265358979 * (284.0 + n) / 365.0);
    const double b = 2.0 * 3.14159265358979 * (n - 81.0) / 364.0;
    const double eot_min = 9.87 * std::sin(2 * b) - 7.53 * std::cos(b) - 1.5 * std::sin(b);
    const double lon_corr = (kRajshahiLon - kStdMeridian) / 15.0;

    const double solar = local_hour + eot_min / 60.0 + lon_corr;
    const double h_deg = 15.0 * (solar - 12.0);
    const double lat = kRajshahiLat * kRad, dec = decl * kRad, h = h_deg * kRad;
    const double sin_el = std::sin(lat) * std::sin(dec) + std::cos(lat) * std::cos(dec) * std::cos(h);
    SolarInfo si;
    si.elevation_deg = std::asin(clampd(sin_el, -1.0, 1.0)) / kRad;
    double az = std::atan2(std::sin(h), std::cos(h) * std::sin(lat) - std::tan(dec) * std::cos(lat)) / kRad;
    si.azimuth_deg = std::fmod(az + 180.0 + 360.0, 360.0);

    const double cos_h0 = (std::sin(-0.833 * kRad) - std::sin(lat) * std::sin(dec)) / (std::cos(lat) * std::cos(dec));
    double h0_hours = 12.0;
    if (cos_h0 >= -1.0 && cos_h0 <= 1.0) h0_hours = (std::acos(cos_h0) / kRad) / 15.0;
    si.sunrise_hour = 12.0 - h0_hours - eot_min / 60.0 - lon_corr;
    si.sunset_hour = 12.0 + h0_hours - eot_min / 60.0 - lon_corr;
    si.day = si.elevation_deg > 0.0;
    const double span = si.sunset_hour - si.sunrise_hour;
    si.day_fraction = span > 0.0 ? clampd((local_hour - si.sunrise_hour) / span, 0.0, 1.0) : 0.0;
    return si;
}

SkyKind sky_kind_for_code(int wmo) {
    if (wmo == 0) return SkyKind::Clear;
    if (wmo == 1 || wmo == 2) return SkyKind::PartlyCloudy;
    if (wmo == 3) return SkyKind::Overcast;
    if (wmo == 45 || wmo == 48) return SkyKind::Fog;
    if (wmo >= 51 && wmo <= 57) return SkyKind::Drizzle;
    if ((wmo >= 61 && wmo <= 67) || (wmo >= 71 && wmo <= 77) || (wmo >= 80 && wmo <= 86)) return SkyKind::Rain;
    if (wmo >= 95) return SkyKind::Thunderstorm;
    return SkyKind::PartlyCloudy;
}

const char* sky_label(SkyKind k) {
    switch (k) {
        case SkyKind::Clear: return "Clear sky";
        case SkyKind::PartlyCloudy: return "Partly cloudy";
        case SkyKind::Overcast: return "Overcast";
        case SkyKind::Fog: return "Fog / dew";
        case SkyKind::Drizzle: return "Light drizzle";
        case SkyKind::Rain: return "Rain";
        case SkyKind::Thunderstorm: return "Thunderstorm";
    }
    return "Partly cloudy";
}

WeatherSnapshot seasonal_default(int month, double hour) {
    WeatherSnapshot s;
    s.valid = false;
    s.from_cache = false;
    s.fetched_at = epoch_now();
    const double daywarm = std::sin(clampd((hour - 6.0) / 12.0, 0.0, 1.0) * 3.14159265358979);
    auto set = [&](double tmin, double tmax, double hum, double vis, double cloud, int code) {
        s.temp_c = tmin + (tmax - tmin) * daywarm;
        s.humidity = hum;
        s.visibility_m = vis;
        s.cloud_cover = cloud;
        s.weather_code = code;
    };
    if (month == 12 || month == 1 || month == 2) {
        // Cool dry winter: dense dawn fog / dew over the Padma, clear by midday.
        const bool foggy = hour < 9.0;
        set(12.0, 24.0, foggy ? 92.0 : 70.0, foggy ? 1200.0 : 8000.0, foggy ? 55.0 : 18.0, foggy ? 45 : 1);
    } else if (month >= 3 && month <= 5) {
        set(24.0, 34.0, 58.0, 9000.0, 30.0, 2);
    } else if (month >= 6 && month <= 9) {
        set(26.0, 31.0, 88.0, 5000.0, 82.0, 63);
    } else {
        set(20.0, 29.0, 70.0, 9000.0, 20.0, 1);
    }
    s.kind = sky_kind_for_code(s.weather_code);
    s.label = sky_label(s.kind);
    return s;
}

// ============================================================================
// Live fetch (Open-Meteo, no API key)
// ============================================================================
bool fetch_weather_now(WeatherSnapshot& out) {
    bool ok = false;
    HINTERNET sess = WinHttpOpen(L"FFGuestReset/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!sess) return false;
    WinHttpSetTimeouts(sess, 4000, 4000, 5000, 8000);
    HINTERNET con = WinHttpConnect(sess, L"api.open-meteo.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (con) {
        const wchar_t* path = L"/v1/forecast?latitude=24.3745&longitude=88.6042"
                              L"&current=temperature_2m,relative_humidity_2m,cloud_cover,visibility,weather_code"
                              L"&timezone=Asia%2FDhaka";
        HINTERNET req = WinHttpOpenRequest(con, L"GET", path, nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE);
        if (req) {
            if (WinHttpSendRequest(req, nullptr, 0, nullptr, 0, 0, 0) &&
                WinHttpReceiveResponse(req, nullptr)) {
                std::string body;
                char buf[4096];
                DWORD got = 0;
                while (WinHttpReadData(req, buf, sizeof(buf), &got) && got > 0) body.append(buf, got);
                auto j = Json::parse(body);
                const Json* cur = j ? j->find("current") : nullptr;
                if (j && cur && cur->is_object()) {
                    out.valid = true;
                    out.from_cache = false;
                    out.fetched_at = epoch_now();
                    out.temp_c = cur->find("temperature_2m") ? cur->find("temperature_2m")->as_double(26.0) : 26.0;
                    out.humidity =
                        cur->find("relative_humidity_2m") ? cur->find("relative_humidity_2m")->as_double(70.0) : 70.0;
                    out.cloud_cover = cur->find("cloud_cover") ? cur->find("cloud_cover")->as_double(30.0) : 30.0;
                    out.visibility_m =
                        cur->find("visibility") ? cur->find("visibility")->as_double(10000.0) : 10000.0;
                    out.weather_code = static_cast<int>(cur->get_int("weather_code", 1));
                    out.kind = sky_kind_for_code(out.weather_code);
                    out.label = sky_label(out.kind);
                    ok = true;
                }
            }
            WinHttpCloseHandle(req);
        }
        WinHttpCloseHandle(con);
    }
    WinHttpCloseHandle(sess);
    return ok;
}

WeatherSnapshot weather_snapshot() {
    // QA overrides bypass the cache and the network entirely for deterministic
    // screenshot verification.
    int fcode = 0;
    if (env_int("FFGR_FORCE_WMO_CODE", fcode)) return forced_observation(fcode);
    if (env_flag("FFGR_FORCE_SEASONAL")) {
        int y = 0, mo = 0, d = 0;
        double hh = 12.0;
        dhaka_now(y, mo, d, hh);  // honours FFGR_FORCE_HOUR / _MONTH / _DAY
        return seasonal_default(mo, hh);
    }
    std::lock_guard<std::mutex> lk(g_mtx);
    if (!g_loaded) {
        g_loaded = true;
        WeatherSnapshot cached;
        int y = 0, mo = 0, d = 0;
        double hh = 12.0;
        dhaka_now(y, mo, d, hh);
        if (load_cache(cached)) {
            g_snap = cached;
        } else {
            g_snap = seasonal_default(mo, hh);
        }
    }
    return g_snap;
}

void weather_start_refresh() {
    if (qa_weather_forced()) return;  // QA mode: never touch the network or cache
    if (g_fetching.exchange(true)) return;
    std::thread([] {
        WeatherSnapshot s;
        const bool ok = fetch_weather_now(s);
        {
            std::lock_guard<std::mutex> lk(g_mtx);
            g_last_fetch = epoch_now();
            if (ok) {
                g_snap = s;
                save_cache(s);
            } else if (!g_loaded) {
                g_loaded = true;
            }
        }
        g_fetching.store(false);
    }).detach();
}

void weather_maybe_refresh(double min_age_sec) {
    if (qa_weather_forced()) return;
    if (g_fetching.load()) return;
    bool due = false;
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        due = (g_last_fetch <= 0.0 || epoch_now() - g_last_fetch > min_age_sec);
    }
    if (due) weather_start_refresh();
}

std::string weather_source_text() {
    int fcode = 0;
    if (env_int("FFGR_FORCE_WMO_CODE", fcode)) return "Forced QA observation";
    if (env_flag("FFGR_FORCE_SEASONAL")) return "Forced QA climate model";
    std::lock_guard<std::mutex> lk(g_mtx);
    if (!g_snap.valid) return "Offline climate model";
    return g_snap.from_cache ? "Cached observation" : "Live · Open-Meteo";
}

}  // namespace ffg
