#pragma once
#include <string>
#include <fstream>
#include <filesystem>
#include <cctype>
#include <cstdlib>
#include <cstdint>
#include <algorithm>

struct Settings {
    // Warm-up & housekeeping
    bool    auto_warmup               = true;   // run warm-up at startup
    int64_t last_warmup_epoch         = 0;      // seconds since epoch (0 = never)

    // Trading controls
    double  risk_pct                  = 30.0;   // % of available funds
    double  max_spread                = 0.50;   // $ absolute
    int     stale_ms                  = 1500;   // ms
    int     max_qty_per_click         = 10;     // contracts

    // Risk gate (token bucket)
    int     risk_max_orders           = 12;     // in window
    int     risk_window_sec           = 60;     // seconds

    // Dynamic ATM re-centering
    double  recenter_strike_step      = 5.0;    // SPXW strike step (pts)
    double  recenter_drift_pts        = 2.5;    // half-step recommended
    int     recenter_warmup_timeout_ms= 1500;   // ms

    // Background account refresher
    bool    acct_refresh_enabled      = true;   // enable background refresh thread
    int     acct_refresh_interval_ms  = 2000;   // polling interval in ms

    // Logging (CSV)
    std::string log_dir               = "";    // empty => use default logs dir next to config
    bool        log_rotate_daily      = true;   // rotate by date (YYYYMMDD)
    uint64_t    log_max_bytes         = 64ull*1024*1024; // size cap for a single file
    int         log_max_files         = 7;      // retain last N files
};

class ConfigStore {
public:
    static std::filesystem::path default_path() {
#ifdef _WIN32
        const char* appdata = std::getenv("APPDATA");
        std::filesystem::path base = appdata ? appdata : ".";
        return base / "LaminarTradingFlow" / "config.ini";
#elif defined(__APPLE__)
        const char* home = std::getenv("HOME");
        std::filesystem::path base = home ? std::filesystem::path(home) : std::filesystem::path(".");
        return base / "Library" / "Application Support" / "LaminarTradingFlow" / "config.ini";
#else
        const char* xdg = std::getenv("XDG_CONFIG_HOME");
        std::filesystem::path base = xdg ? std::filesystem::path(xdg)
                                         : (std::filesystem::path(std::getenv("HOME") ? std::getenv("HOME") : ".") / ".config");
        return base / "LaminarTradingFlow" / "config.ini";
#endif
    }

    static Settings load() {
        Settings s;
        auto p = default_path();
        std::ifstream in(p);
        if (!in) return s; // defaults for first run

        std::string line;
        while (std::getline(in, line)) {
            if (line.empty() || line[0]=='#' || line[0]==';') continue;
            auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            auto key = trim(line.substr(0, eq));
            auto val = trim(line.substr(eq+1));
            if (key == "auto_warmup") {
                lowercase(val);
                s.auto_warmup = (val=="1" || val=="true" || val=="on" || val=="yes");
            } else if (key == "last_warmup_epoch") {
                try { s.last_warmup_epoch = std::stoll(val); } catch(...) {}
            } else if (key == "risk_pct") {
                try { s.risk_pct = std::stod(val); } catch(...) {}
            } else if (key == "max_spread") {
                try { s.max_spread = std::stod(val); } catch(...) {}
            } else if (key == "stale_ms") {
                try { s.stale_ms = std::stoi(val); } catch(...) {}
            } else if (key == "max_qty_per_click") {
                try { s.max_qty_per_click = std::stoi(val); } catch(...) {}
            } else if (key == "risk_max_orders") {
                try { s.risk_max_orders = std::stoi(val); } catch(...) {}
            } else if (key == "risk_window_sec") {
                try { s.risk_window_sec = std::stoi(val); } catch(...) {}
            } else if (key == "recenter_strike_step") {
                try { s.recenter_strike_step = std::stod(val); } catch(...) {}
            } else if (key == "recenter_drift_pts") {
                try { s.recenter_drift_pts = std::stod(val); } catch(...) {}
            } else if (key == "recenter_warmup_timeout_ms") {
                try { s.recenter_warmup_timeout_ms = std::stoi(val); } catch(...) {}
            } else if (key == "acct_refresh_enabled") {
                lowercase(val);
                s.acct_refresh_enabled = (val=="1" || val=="true" || val=="on" || val=="yes");
            } else if (key == "acct_refresh_interval_ms") {
                try { s.acct_refresh_interval_ms = std::stoi(val); } catch(...) {}
            } else if (key == "log_dir") {
                s.log_dir = val;
            } else if (key == "log_rotate_daily") {
                lowercase(val);
                s.log_rotate_daily = (val=="1" || val=="true" || val=="on" || val=="yes");
            } else if (key == "log_max_bytes") {
                try { s.log_max_bytes = static_cast<uint64_t>(std::stoull(val)); } catch(...) {}
            } else if (key == "log_max_files") {
                try { s.log_max_files = std::stoi(val); } catch(...) {}
            }
        }

        // Sanitation (match UI clamps)
        s.risk_pct                  = clamp(s.risk_pct, 1.0, 100.0);
        s.max_spread                = std::max(0.05, s.max_spread);
        s.stale_ms                  = std::max(300, s.stale_ms);
        s.max_qty_per_click         = std::max(1, s.max_qty_per_click);
        s.risk_max_orders           = std::max(1, s.risk_max_orders);
        s.risk_window_sec           = std::max(1, s.risk_window_sec);
        s.recenter_strike_step      = std::max(1.0, s.recenter_strike_step);
        s.recenter_drift_pts        = std::max(0.5, s.recenter_drift_pts);
        s.recenter_warmup_timeout_ms= std::max(300, s.recenter_warmup_timeout_ms);

        s.acct_refresh_interval_ms  = std::max(200, s.acct_refresh_interval_ms);
        s.log_max_files             = std::max(1, s.log_max_files);
        // 1MB .. 1GB bounds for safety
        if (s.log_max_bytes < 1ull*1024*1024) s.log_max_bytes = 1ull*1024*1024;
        if (s.log_max_bytes > 1024ull*1024*1024) s.log_max_bytes = 1024ull*1024*1024;

        return s;
    }

    static void save(const Settings& s) {
        auto p = default_path();
        std::error_code ec;
        std::filesystem::create_directories(p.parent_path(), ec);
        std::ofstream out(p, std::ios::trunc);
        if (!out) return;

        out << "# LaminarTradingFlow configuration\n";
        out << "auto_warmup="                  << (s.auto_warmup ? "1" : "0") << "\n";
        out << "last_warmup_epoch="            << s.last_warmup_epoch << "\n";

        out << "risk_pct="                     << s.risk_pct << "\n";
        out << "max_spread="                   << s.max_spread << "\n";
        out << "stale_ms="                     << s.stale_ms << "\n";
        out << "max_qty_per_click="            << s.max_qty_per_click << "\n";

        out << "risk_max_orders="              << s.risk_max_orders << "\n";
        out << "risk_window_sec="              << s.risk_window_sec << "\n";

        out << "recenter_strike_step="         << s.recenter_strike_step << "\n";
        out << "recenter_drift_pts="           << s.recenter_drift_pts << "\n";
        out << "recenter_warmup_timeout_ms="   << s.recenter_warmup_timeout_ms << "\n";

        out << "acct_refresh_enabled="          << (s.acct_refresh_enabled ? "1" : "0") << "\n";
        out << "acct_refresh_interval_ms="      << s.acct_refresh_interval_ms << "\n";

        out << "log_dir="                      << s.log_dir << "\n";
        out << "log_rotate_daily="             << (s.log_rotate_daily ? "1" : "0") << "\n";
        out << "log_max_bytes="                << s.log_max_bytes << "\n";
        out << "log_max_files="                << s.log_max_files << "\n";
    }

private:
    static std::string trim(const std::string& x) {
        size_t i=0, j=x.size();
        while (i<j && std::isspace((unsigned char)x[i])) ++i;
        while (j>i && std::isspace((unsigned char)x[j-1])) --j;
        return x.substr(i, j-i);
    }
    static void lowercase(std::string& s) {
        for (auto& ch : s) ch = (char)std::tolower((unsigned char)ch);
    }
    template<typename T>
    static T clamp(T v, T lo, T hi) {
        return (v<lo)?lo:((v>hi)?hi:v);
    }
};
