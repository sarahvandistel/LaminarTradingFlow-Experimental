#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <string>
#include <vector>
#include <optional>
#include <thread>
#include <mutex>
#include <fstream>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <cstring>
#include <filesystem>
#include <memory>

#include "broadcast_queue.h"
#include "control_bus.h"
#include "order_manager.h"
#include "ib_client.h"
#include "metrics.h"
#include "rt_tuning.h"
#include "risk_gate.h"
#include "config_store.h"

// ImGui/GLFW/OpenGL
#include "imgui.h"
#include "backends/imgui_impl_glfw.h"
#include "backends/imgui_impl_opengl3.h"
// Ensure GLEW is included before GLFW and gl.h
#if defined(IMGUI_IMPL_OPENGL_LOADER_GLEW)
  #include <GL/glew.h>
#endif
#include <GLFW/glfw3.h>

#if defined(IMGUI_IMPL_OPENGL_LOADER_GLAD)
  #include <glad/glad.h>
#elif defined(IMGUI_IMPL_OPENGL_LOADER_GLEW)
  // already included
#elif defined(IMGUI_IMPL_OPENGL_LOADER_GL3W)
  #include <GL/gl3w.h>
#else
  #error "No OpenGL loader selected"
#endif

#if defined(_WIN32)
  #define LTF_LOCALTIME(tp, tm) localtime_s(&(tm), (tp))
#else
  #define LTF_LOCALTIME(tp, tm) localtime_r((tp), &(tm))
#endif

// ---------- SPMC queue (lossy) ----------
using TickBQ = BroadcastQueue<TickEvent, 1<<12>;
static TickBQ g_bq;

// ---------- SPSC control bus (lossless) ----------
using CtrlBus = SpscRing<ControlEvent, 1024>;
static CtrlBus g_ctrl;

// ---------- Logger consumer (spin-then-park) ----------
class CsvLogger {
public:
    CsvLogger(const std::filesystem::path& dir,
              const std::string& baseName,
              bool rotateDaily,
              uint64_t maxBytes,
              int maxFiles)
        : dir_(dir), baseName_(baseName), rotateDaily_(rotateDaily), maxBytes_(maxBytes), maxFiles_(maxFiles) {
        std::error_code ec; std::filesystem::create_directories(dir_, ec);
        thr_ = std::thread([this]{ run(); });
    }
    ~CsvLogger() { stop_ = true; if (thr_.joinable()) thr_.join(); }
private:
    std::filesystem::path dir_;
    std::string baseName_;
    bool rotateDaily_;
    uint64_t maxBytes_;
    int maxFiles_;

    std::atomic<bool> stop_{false};
    TickBQ::Cursor cur_{};
    std::thread thr_{};

    std::ofstream f_{};
    std::filesystem::path currentPath_{};
    std::string currentDay_{}; // YYYYMMDD
    uint64_t bytesInFile_{0};

    static std::string local_yyyymmdd() {
        std::time_t tt = std::time(nullptr);
        std::tm tm{}; LTF_LOCALTIME(&tt, tm);
        char b[9] = {0};
        if (std::strftime(b, sizeof(b), "%Y%m%d", &tm) == 0) return std::string("00000000");
        return std::string(b);
    }

    static bool parse_index_from_name(const std::string& name, const std::string& base, const std::string& day, int& outIdx) {
        // base-day.csv or base-day.N.csv
        std::string stem = base + "-" + day;
        if (name == stem + ".csv") { outIdx = 0; return true; }
        if (name.rfind(stem + ".", 0) == 0 && name.size() > stem.size()+5) {
            auto dot = name.find_last_of('.');
            if (dot != std::string::npos && name.substr(dot) == ".csv") {
                std::string idxs = name.substr(stem.size()+1, dot - (stem.size()+1));
                try { outIdx = std::stoi(idxs); return true; } catch(...) {}
            }
        }
        return false;
    }

    void enforce_retention() {
        if (maxFiles_ <= 0) return;
        std::vector<std::filesystem::directory_entry> files;
        std::error_code ec;
        for (auto& de : std::filesystem::directory_iterator(dir_, ec)) {
            if (!de.is_regular_file()) continue;
            auto fn = de.path().filename().string();
            if (fn.rfind(baseName_ + "-", 0) == 0 && de.path().extension() == ".csv") files.push_back(de);
        }
        std::sort(files.begin(), files.end(), [](auto& a, auto& b){ return a.path().filename().string() < b.path().filename().string(); });
        if ((int)files.size() > maxFiles_) {
            int toRemove = (int)files.size() - maxFiles_;
            for (int i=0; i<toRemove; ++i) { std::error_code ec2; std::filesystem::remove(files[i].path(), ec2); }
        }
    }

    void open_for_day(const std::string& day) {
        // Find highest existing index for the day, pick last if under cap else next
        int maxIdx = -1; uint64_t sizeAtIdx = 0;
        std::error_code ec;
        for (auto& de : std::filesystem::directory_iterator(dir_, ec)) {
            auto fn = de.path().filename().string(); int idx;
            if (parse_index_from_name(fn, baseName_, day, idx)) {
                if (idx > maxIdx) { maxIdx = idx; sizeAtIdx = (uint64_t)std::filesystem::file_size(de.path(), ec); }
            }
        }
        int idxToUse = 0; bool append = false;
        if (maxIdx >= 0) {
            if (sizeAtIdx < maxBytes_) { idxToUse = maxIdx; append = true; }
            else idxToUse = maxIdx + 1;
        }
        currentPath_ = dir_ / (baseName_ + "-" + day + (idxToUse==0?"":"."+std::to_string(idxToUse)) + ".csv");
        bool existed = std::filesystem::exists(currentPath_);
        f_.close();
        f_.open(currentPath_, std::ios::binary | std::ios::out | (append? std::ios::app : std::ios::trunc));
        if (!f_) return;
        uint64_t sz = 0;
        if (append && existed) {
            std::error_code ec2; sz = (uint64_t)std::filesystem::file_size(currentPath_, ec2);
        }
        bytesInFile_ = sz;
        if (bytesInFile_ == 0) {
            // Write header
            static const char* header = "ts_ns,kind,conId,right,strike,v1,v2\n";
            f_.write(header, (std::streamsize)std::strlen(header));
            bytesInFile_ += (uint64_t)std::strlen(header);
        }
        currentDay_ = day;
        enforce_retention();
    }

    void maybe_rotate(uint64_t pendingBytes) {
        if (!f_) return;
        std::string day = local_yyyymmdd();
        if (rotateDaily_ && !currentDay_.empty() && day != currentDay_) {
            open_for_day(day);
            return;
        }
        if (bytesInFile_ + pendingBytes >= maxBytes_) {
            // Rotate to next index on same day
            std::string d = currentDay_.empty()? day : currentDay_;
            int dummy = 0; // force next index by pretending size is max
            (void)dummy;
            // open_for_day scans to pick next index automatically if last is full
            open_for_day(d);
        }
    }

    void run() {
        // initial open
        open_for_day(local_yyyymmdd());
        if (!f_) return;

        std::string outbuf; outbuf.reserve(64*1024);
        auto last_flush = std::chrono::steady_clock::now();
        TickEvent ev;
        while (!stop_) {
            bool any=false;
            for (int spins=0; spins<400; ++spins) {
                if (g_bq.poll(cur_, ev)) {
                    any = true;
                    char line[160];
                    int n = std::snprintf(line, sizeof(line), "%llu,%d,%d,%c,%.6f,%.6f,%.6f\n",
                        (unsigned long long)ev.ts_ns, (int)ev.kind, ev.conId, ev.right, ev.strike, ev.v1, ev.v2);
                    if (n > 0) outbuf.append(line, (size_t)std::min(n, (int)sizeof(line)));
                } else break;
            }
            auto now = std::chrono::steady_clock::now();
            if (!outbuf.empty() && (outbuf.size() >= 64*1024 || (now - last_flush) > std::chrono::milliseconds(100))) {
                maybe_rotate((uint64_t)outbuf.size());
                if (!f_) { outbuf.clear(); last_flush = now; continue; }
                f_.write(outbuf.data(), (std::streamsize)outbuf.size());
                f_.flush();
                bytesInFile_ += (uint64_t)outbuf.size();
                outbuf.clear();
                last_flush = now;
            }
            if (!any) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        if (!outbuf.empty()) { maybe_rotate((uint64_t)outbuf.size()); if (f_) { f_.write(outbuf.data(), (std::streamsize)outbuf.size()); f_.flush(); bytesInFile_ += (uint64_t)outbuf.size(); } }
    }
};

// Lightweight background refresher to avoid polling on UI thread
class BackgroundRefresher {
public:
    explicit BackgroundRefresher(IbClient& ib, int interval_ms = 2000)
        : ib_(ib), interval_ms_(interval_ms) { thr_ = std::thread([this]{ run(); }); }
    ~BackgroundRefresher() { stop_ = true; if (thr_.joinable()) thr_.join(); }
    void setIntervalMs(int ms) { interval_ms_.store(std::max(200, ms)); }
private:
    IbClient& ib_;
    std::atomic<bool> stop_{false};
    std::thread thr_{};
    std::atomic<int> interval_ms_{2000};
    void run() {
        using namespace std::chrono;
        while (!stop_) {
            if (!ib_.isConnected()) { std::this_thread::sleep_for(milliseconds(500)); continue; }
            ib_.reqFunds();
            ib_.reqPositionsOnce();
            int ms = interval_ms_.load();
            for (int elapsed=0; elapsed<ms && !stop_; elapsed+=50) std::this_thread::sleep_for(milliseconds(50));
        }
    }
};

// ---------- Time & Holidays ----------
#if USE_DATE_TZ
  #include "date/date.h"
  #include "date/tz.h"
  // Avoid ambiguous symbols with C++20 <chrono> by qualifying Howard Hinnant's date
  namespace hh = date;

  // Cached NY time zone accessor
  static inline const hh::time_zone* ny_tz() {
      static const hh::time_zone* tz = hh::locate_zone("America/New_York");
      return tz;
  }

  static bool is_before_1400_ET() {
      auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
      auto ny  = hh::zoned_time{ny_tz(), now};
      auto lt  = ny.get_local_time();
      auto tod = hh::make_time(lt.time_since_epoch() % hh::days{1});
      return tod.hours().count() < 14;
  }
  static hh::year_month_day today_ET() {
      auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
      auto ny  = hh::zoned_time{ny_tz(), now};
      return hh::year_month_day{ hh::floor<hh::days>(ny.get_local_time()) };
  }
  static hh::sys_days easter_sunday(hh::year y) {
      int Y = int(y);
      int a=Y%19, b=Y/100, c=Y%100, d=b/4, e=b%4, f=(b+8)/25, g=(b-f+1)/3;
      int h=(19*a + b - d - g + 15)%30, i=c/4, k=c%4;
      int l=(32 + 2*e + 2*i - h - k)%7, m=(a + 11*h + 22*l)/451;
      int month=(h + l - 7*m + 114)/31, day=((h + l - 7*m + 114)%31) + 1;
      return hh::sys_days{ y / hh::month{static_cast<unsigned>(month)} / hh::day{static_cast<unsigned>(day)} };
  }
  static hh::year_month_day observed_if_weekend(hh::year_month_day d) {
      auto wd = hh::weekday(d);
      if (wd == hh::Saturday) return hh::year_month_day{ hh::sys_days{d} - hh::days{1} };
      if (wd == hh::Sunday)   return hh::year_month_day{ hh::sys_days{d} + hh::days{1} };
      return d;
  }

  // Build and cache US market holidays per year (observed)
  static std::unordered_set<long long> build_us_market_holidays_for_year(int Y) {
      std::unordered_set<long long> out; out.reserve(16);
      hh::year y{Y};
      auto add = [&](hh::year_month_day d){ out.insert(hh::sys_days{d}.time_since_epoch().count()); };
      auto newyears     = observed_if_weekend(y/hh::January/1);
      auto mlk          = hh::year_month_day{ y/hh::January/ hh::Monday[3] };
      auto presidents   = hh::year_month_day{ y/hh::February/hh::Monday[3] };
      auto good_friday  = hh::year_month_day{ easter_sunday(y) - hh::days{2} };
      auto memorial     = hh::year_month_day{ y/hh::May/     hh::Monday[hh::last] };
      auto juneteenth   = observed_if_weekend(y/hh::June/19);
      auto independence = observed_if_weekend(y/hh::July/4);
      auto labor        = hh::year_month_day{ y/hh::September/hh::Monday[1] };
      auto thanksgiving = hh::year_month_day{ y/hh::November/hh::Thursday[4] };
      auto christmas    = observed_if_weekend(y/hh::December/25);
      add(newyears); add(mlk); add(presidents); add(good_friday); add(memorial);
      add(juneteenth); add(independence); add(labor); add(thanksgiving); add(christmas);
      return out;
  }
  static bool is_us_market_holiday(hh::year_month_day d) {
      static std::unordered_map<int, std::unordered_set<long long>> holiday_cache;
      int Y = int(d.year());
      auto it = holiday_cache.find(Y);
      if (it == holiday_cache.end()) {
          it = holiday_cache.emplace(Y, build_us_market_holidays_for_year(Y)).first;
      }
      long long key = hh::sys_days{d}.time_since_epoch().count();
      const auto& set = it->second;
      return set.find(key) != set.end();
  }
  static bool is_weekend(hh::year_month_day d) {
      auto wd = hh::weekday(d);
      return wd == hh::Saturday || wd == hh::Sunday;
  }
  static hh::year_month_day next_trading_day(hh::year_month_day d) {
      do { d = hh::year_month_day{ hh::sys_days{d} + hh::days{1} }; }
      while (is_weekend(d) || is_us_market_holiday(d));
      return d;
  }
  static std::string ymd_to_yyyymmdd(hh::year_month_day d) {
      std::ostringstream os; os<<d; auto s=os.str(); s.erase(std::remove(s.begin(),s.end(),'-'), s.end()); return s;
  }
  static std::string today_yyyymmdd_ET()        { return ymd_to_yyyymmdd(today_ET()); }
  static std::string next_trading_yyyymmdd_ET() { return ymd_to_yyyymmdd(next_trading_day(today_ET())); }
#else
  static bool is_before_1400_ET() {
      const char* f = std::getenv("LTF_FORCE_AFTER_1400"); return !(f && *f=='1');
  }
  struct ymd { int y,m,d; };
  static ymd today_ET(){ std::time_t t=std::time(nullptr); std::tm tm{}; LTF_LOCALTIME(&t, tm); return {1900+tm.tm_year,1+tm.tm_mon,tm.tm_mday}; }
  static ymd next_trading_day(ymd d){ std::tm tm{}; tm.tm_year=d.y-1900; tm.tm_mon=d.m-1; tm.tm_mday=d.d+1; std::mktime(&tm); return {1900+tm.tm_year,1+tm.tm_mon,tm.tm_mday}; }
  static std::string ymd_to_yyyymmdd(ymd d){ char b[32]; std::snprintf(b,sizeof(b),"%04d%02d%02d",d.y,d.m,d.d); return b; }
  static std::string today_yyyymmdd_ET()        { return ymd_to_yyyymmdd(today_ET()); }
  static std::string next_trading_yyyymmdd_ET() { return ymd_to_yyyymmdd(next_trading_day(today_ET())); }
#endif

static double round_to(double x, double step) { return std::round(x/step)*step; }

// ---------- Engine state ----------
struct OrderKey; // forward (defined in order_manager.h)
struct OptionSlot {
    OrderKey key;
    double bid=0, ask=0, gamma=0;
    uint64_t ts_ns=0;
};
struct EngineState {
    alignas(64) double   spxLast{0.0};
    alignas(64) uint64_t spxTs_ns{0};
    std::array<OptionSlot,6> slots{};
    std::optional<OrderKey> callStar, putStar;
    std::vector<PositionRec> positions;
    double availableFundsUSD{0.0};
    double riskPct{30.0};
    double maxSpread{0.50};
    int    staleMs{1500};
    int    contractMult{100};
    int    maxQtyPerClick{10};
};

// ---------- Engine ----------
template<typename OM>
class EngineT {
public:
    EngineT(IbClient& ib, OM& om, Metrics& m): ib_(ib), om_(om), metrics_(m) {}
    void pollTicks() {
        TickEvent ev; bool any=false;
        while (g_bq.poll(cur_, ev)) {
            any=true;
            switch (ev.kind) {
                case EvKind::UnderlyingLast: st_.spxLast = ev.v1; st_.spxTs_ns = ev.ts_ns; break;
                case EvKind::OptQuote:   updateQuote(ev.conId, ev.v1, ev.v2, ev.ts_ns); break;
                case EvKind::OptGreek:   updateGreek(ev.conId, ev.v1, ev.ts_ns); break;
            }
        }
        if (any) selectHighestGamma();
    }
    EngineState& state() { return st_; }
    void refreshFunds()     { st_.availableFundsUSD = ib_.availableFunds(); }
    void refreshPositions() { st_.positions = ib_.positions(); }

    bool isUnderlyingFresh() const {
        if (st_.spxTs_ns == 0) return false;
        auto now_ns = (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
                          std::chrono::steady_clock::now().time_since_epoch()).count();
        return (now_ns - st_.spxTs_ns) <= (uint64_t)st_.staleMs * 1'000'000ULL;
    }
    bool isHealthy(char right, std::string* reason=nullptr) const {
        if (!isUnderlyingFresh()) { if (reason) *reason="Underlying stale"; return false; }
        const auto star = (right=='C') ? st_.callStar : st_.putStar;
        if (!star) { if (reason) *reason="No star contract yet"; return false; }
        const OptionSlot* s = findSlotByConId(star->conId);
        if (!s) { if (reason)*reason="No quotes for star"; return false; }
        if (s->ts_ns == 0) { if (reason) *reason="Option quotes missing"; return false; }
        auto now_ns = (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
                          std::chrono::steady_clock::now().time_since_epoch()).count();
        if ((now_ns - s->ts_ns) > (uint64_t)st_.staleMs * 1'000'000ULL) { if (reason)*reason="Option quotes stale"; return false; }
        if (s->ask <= 0 || s->bid <= 0) { if (reason) *reason="Invalid NBBO"; return false; }
        double spread = s->ask - s->bid;
        if (spread > st_.maxSpread) { if (reason) *reason="Spread too wide"; return false; }
        return true;
    }

    void longSide(char right) {
        auto t0 = std::chrono::steady_clock::now();

        std::string why;
        if (!isHealthy(right, &why)) return;
        const auto star = (right=='C') ? st_.callStar : st_.putStar;
        const OptionSlot* slot = findSlotByConId(star->conId); if (!slot) return;
        const double mid = (slot->bid + slot->ask)*0.5;

        int qty = (int)std::floor((st_.riskPct/100.0)*st_.availableFundsUSD / (mid*st_.contractMult));
        if (qty < 1) qty = 1;
        if (qty > st_.maxQtyPerClick) qty = st_.maxQtyPerClick;

        OrderRequest rq; rq.key=*star; rq.action="BUY"; rq.quantity=qty; rq.key.minTick = star->minTick;
        rq.lmtMid = mid; rq.lmtEdge = slot->ask; rq.ioc=true; rq.orderRef = (right=='C'?"LongCall":"LongPut");

        auto t1 = std::chrono::steady_clock::now();
        uint32_t us_guard = (uint32_t)std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
        metrics_.pretrade_guard_us.add(us_guard);

        om_.submitWithEscalation(rq, OM::Clock::now());
    }

    void flatten() {
        for (auto& p : st_.positions) {
            const OptionSlot* slot = findSlotByConId(p.conId);
            if (!slot) continue;
            OrderRequest rq;
            rq.key = OrderKey{p.conId, p.right, p.strike, /*minTick*/0.05, std::string(p.expiry)};
            rq.action="SELL"; rq.quantity=p.qty; rq.lmtMid=(slot->bid+slot->ask)*0.5; rq.lmtEdge=slot->bid;
            rq.ioc=true; rq.orderRef="Flatten";
            om_.submitWithEscalation(rq);
        }
        ib_.reqFunds();
    }
    void reverse() { bool had=!st_.positions.empty(); char opp='P'; if (had){ opp=(st_.positions.front().right=='C')?'P':'C'; flatten(); } longSide(opp); }

    // Rebuild conId -> slot index map after slots array is refreshed
    void rebuildConIdIndex() {
        conIdToSlotIndex_.clear();
        for (size_t i = 0; i < st_.slots.size(); ++i) {
            int cid = st_.slots[i].key.conId;
            if (cid != 0) conIdToSlotIndex_[cid] = static_cast<int>(i);
        }
    }

private:
    IbClient& ib_;
    OM& om_;
    Metrics& metrics_;
    EngineState st_;
    TickBQ::Cursor cur_{};

    // Fast lookup for slot by conId
    std::unordered_map<int,int> conIdToSlotIndex_;

    void updateQuote(int conId, double bid, double ask, uint64_t ts) {
        if (OptionSlot* s = findSlotByConId(conId)) { s->bid=bid; s->ask=ask; s->ts_ns=ts; }
    }
    void updateGreek(int conId, double gamma, uint64_t ts) {
        if (OptionSlot* s = findSlotByConId(conId)) { s->gamma=gamma; s->ts_ns=ts; }
    }
    OptionSlot* findSlotByConId(int conId) const {
        auto it = conIdToSlotIndex_.find(conId);
        if (it != conIdToSlotIndex_.end()) return const_cast<OptionSlot*>(&st_.slots[it->second]);
        return nullptr;
    }
    void selectHighestGamma() {
        st_.callStar.reset(); st_.putStar.reset();
        double gc=-1,gp=-1;
        for (auto& s : st_.slots) {
            if (s.key.conId==0) continue;
            if (s.key.right=='C') { if (s.gamma>gc) { gc=s.gamma; st_.callStar=s.key; } }
            else { if (s.gamma>gp) { gp=s.gamma; st_.putStar=s.key; } }
        }
    }
};

using OMType = OrderManager<MidThenEdgeAfter3s>;
using Engine = EngineT<OMType>;

// ---------- Safe hot-path warm-up (no IB calls, no live queues) ----------
static void run_hotpath_warmup_safe(Metrics& metrics, Engine& engine) {
    auto slots_backup = engine.state().slots;
    const double   spx_backup  = engine.state().spxLast;
    const uint64_t ts_backup   = engine.state().spxTs_ns;

    for (auto& s : engine.state().slots) {
        s.bid   = 0.01;
        s.ask   = 0.02;
        s.gamma = 0.0;
        s.ts_ns = ts_backup ? ts_backup : 1;
    }
    engine.state().spxLast   = spx_backup ? spx_backup : 5000.0;
    engine.state().spxTs_ns  = ts_backup ? ts_backup : 1;

    // warm queue code paths using a temporary ring
    BroadcastQueue<TickEvent, 1<<10> tmp;
    typename BroadcastQueue<TickEvent, 1<<10>::Cursor c{};
    TickEvent ev{EvKind::UnderlyingLast, 0,'?',0.0, engine.state().spxLast, 0.0, engine.state().spxTs_ns};
    for (int i=0;i<1024;++i) tmp.push(ev);
    TickEvent out{};
    while (tmp.poll(c, out)) { /* drain */ }

    metrics.pretrade_guard_us.add(0);
    metrics.place_call_us.add(0);
    metrics.ack_latency_us.add(0);
    metrics.button_to_place_us.add(0);
    metrics.escalation_overshoot_us.add(0);

    engine.state().slots    = slots_backup;
    engine.state().spxLast  = spx_backup;
    engine.state().spxTs_ns = ts_backup;
}

static std::string format_epoch_local(int64_t epoch_secs) {
    if (epoch_secs <= 0) return "—";
    std::time_t tt = (std::time_t)epoch_secs;
    std::tm tm{}; 
    LTF_LOCALTIME(&tt, tm);
    char buf[32]; std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm);
    return std::string(buf);
}

// ---------- Dynamic ATM re‑centering controller ----------
class RecenterController {
public:
    double strikeStepPts = 5.0;   // SPXW 5-pt strikes
    double driftThreshold = 2.5;  // half a strike
    int    warmupTimeoutMs = 1500;

    bool warming{false};
    bool activeZeroDte{true};
    double activeCenter{0.0};
    std::string activeExpiry;

    void init(IbClient* ib) { ib_ = ib; warm_.reserve(6); activeConIds_.reserve(6); warmIdx_.reserve(6); }
    template<typename OM>
    void tick(EngineT<OM>& engine) {
        if (!ib_) return;
        const double spx = engine.state().spxLast;
        if (spx <= 0) return;

        updateEtCacheIfNeeded();
        const bool wantZero = et_.before1400;
        const std::string wantExpiry = wantZero ? et_.today : et_.next_trading;

        const double atm = round_to(spx, strikeStepPts);
        bool need = activeConIds_.empty()
                    || (wantZero != activeZeroDte)
                    || (std::fabs(atm - activeCenter) >= driftThreshold);

        if (need && !warming) beginWarmup(atm, wantZero, wantExpiry);
        if (warming) pumpWarmup(engine);
    }

    void ui_status_line() const {
        if (warming) ImGui::Text("Universe: warming… new ATM %.0f %s", warmCenter_, warmZero_?"(0-dte)":"(1-dte)");
        else         ImGui::Text("Universe: ATM %.0f %s", activeCenter, activeZeroDte?"(0-dte)":"(1-dte)");
    }

private:
    struct WarmEnt {
        int conId{0}; char right{'C'}; double strike{0.0}; double minTick{0.05};
        std::string expiry; std::string localSymbol;
        bool qSeen{false}; bool gSeen{false};
        double bid{0.0}, ask{0.0}, gamma{0.0}; uint64_t ts_ns{0};
    };

    // Cache ET-derived values once per second
    struct EtCache {
        std::chrono::system_clock::time_point last_sec{};
        bool        before1400{true};
        std::string today;
        std::string next_trading;
    };

    void updateEtCacheIfNeeded() {
        auto now_sec = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
        if (now_sec != et_.last_sec) {
            et_.before1400   = is_before_1400_ET();
            et_.today        = today_yyyymmdd_ET();
            et_.next_trading = next_trading_yyyymmdd_ET();
            et_.last_sec     = now_sec;
        }
    }

    IbClient* ib_{nullptr};

    std::vector<int> activeConIds_;

    bool warmZero_{true};
    double warmCenter_{0.0};
    std::string warmExpiry_;
    std::vector<WarmEnt> warm_;
    std::unordered_map<int,int> warmIdx_;
    TickBQ::Cursor warmCur_{};
    std::chrono::steady_clock::time_point warmStart_{};
    EtCache et_{};

    void beginWarmup(double newCenter, bool zero_dte, const std::string& expiry) {
        warm_.clear(); warmIdx_.clear();
        const double strikes[3] = { newCenter, newCenter - strikeStepPts, newCenter + strikeStepPts };
        for (int i=0;i<3;i++) {
            if (auto cdC = ib_->resolveOption(expiry, strikes[i], "C")) {
                int conId = cdC->contract.conId;
                ib_->subOption(conId, cdC->contract.localSymbol);
                WarmEnt e; e.conId=conId; e.right='C'; e.strike=strikes[i]; e.minTick=cdC->minTick; e.expiry = zero_dte?"0-dte":"1-dte"; e.localSymbol=cdC->contract.localSymbol;
                int idx = static_cast<int>(warm_.size());
                warm_.push_back(e); warmIdx_[conId]=idx;
            }
            if (auto cdP = ib_->resolveOption(expiry, strikes[i], "P")) {
                int conId = cdP->contract.conId;
                ib_->subOption(conId, cdP->contract.localSymbol);
                WarmEnt e; e.conId=conId; e.right='P'; e.strike=strikes[i]; e.minTick=cdP->minTick; e.expiry = zero_dte?"0-dte":"1-dte"; e.localSymbol=cdP->contract.localSymbol;
                int idx = static_cast<int>(warm_.size());
                warm_.push_back(e); warmIdx_[conId]=idx;
            }
        }
        warmZero_ = zero_dte; warmExpiry_ = expiry; warmCenter_ = newCenter;
        warmStart_ = std::chrono::steady_clock::now();
        warming = true;
        g_bq.jump_to_tip(warmCur_);
    }

    template<typename OM>
    void pumpWarmup(EngineT<OM>& engine) {
        TickEvent ev;
        while (g_bq.poll(warmCur_, ev)) {
            auto it = warmIdx_.find(ev.conId);
            if (it == warmIdx_.end()) continue;
            WarmEnt* w = &warm_[it->second];
            if (ev.kind == EvKind::OptQuote) {
                w->bid = ev.v1; w->ask = ev.v2; w->qSeen = (w->bid > 0 && w->ask > 0); w->ts_ns = ev.ts_ns;
            } else if (ev.kind == EvKind::OptGreek) {
                w->gamma = ev.v1; w->gSeen = (w->gamma != 0.0); w->ts_ns = ev.ts_ns;
            }
        }
        const bool allOk = warm_.size() == 6 && std::all_of(warm_.begin(), warm_.end(), [](const WarmEnt& e){ return e.qSeen && e.gSeen; });
        const bool timeout = (std::chrono::steady_clock::now() - warmStart_) > std::chrono::milliseconds(warmupTimeoutMs);
        if (allOk || timeout) commit(engine);
    }

    WarmEnt* findWarm(int conId) {
        for (auto& e : warm_) if (e.conId == conId) return &e; return nullptr;
    }

    template<typename OM>
    void commit(EngineT<OM>& engine) {
        std::array<OptionSlot,6> fresh{};
        auto put_slot=[&](char right, double strike) -> int {
            if (right=='C') return (strike==warmCenter_)?0 : (strike<warmCenter_?1:2);
            else            return 3 + ((strike==warmCenter_)?0 : (strike<warmCenter_?1:2));
        };
        for (auto& e : warm_) {
            int idx = put_slot(e.right, e.strike);
            fresh[idx].key = OrderKey{e.conId, e.right, e.strike, e.minTick, e.expiry};
            fresh[idx].bid = e.bid; fresh[idx].ask = e.ask; fresh[idx].gamma = e.gamma; fresh[idx].ts_ns = e.ts_ns;
        }

        engine.state().slots = fresh;
        engine.state().callStar.reset();
        engine.state().putStar.reset();
        engine.rebuildConIdIndex();

        for (int cid : activeConIds_) ib_->unsubscribeOptionByConId(cid);

        activeConIds_.clear(); activeConIds_.reserve(warm_.size());
        for (auto& e : warm_) activeConIds_.push_back(e.conId);
        activeZeroDte = warmZero_;
        activeCenter  = warmCenter_;
        activeExpiry  = warmExpiry_;
        warming = false;
    }
};

int main(int argc, char** argv) {
    // Low-latency runtime hygiene
    ltf_enable_ftz_daz();
    ltf_lock_process_memory();
    ltf_set_current_thread_affinity_from_env("LTF_PIN_UI_CORE"); // optional

    const char* IB_HOST = (argc>1? argv[1] : "127.0.0.1");
    int IB_PORT = (argc>2? std::atoi(argv[2]) : 7497);
    int IB_CID  = (argc>3? std::atoi(argv[3]) : 77);

    IbClient ib;
    if (!ib.connect(IB_HOST, IB_PORT, IB_CID)) {
        std::fprintf(stderr,"Failed to connect to IB TWS/Gateway.\n");
        return 1;
    }

    // Wire buses
    ib.onEvent   = [](const TickEvent& ev){ g_bq.push(ev); };
    ib.onControl = [](const ControlEvent& ev){ g_ctrl.push(ev); };

    // Load settings early (used by logger and background refresher)
    Settings settings = ConfigStore::load();

    // Logger (rotating)
    std::filesystem::path logDir = !settings.log_dir.empty()
        ? std::filesystem::path(settings.log_dir)
        : (ConfigStore::default_path().parent_path() / "logs");
    CsvLogger logger(logDir, "ltf_ticks",
                     settings.log_rotate_daily,
                     settings.log_max_bytes,
                     settings.log_max_files);

    // Base subscriptions
    ib.subSPX();
    ib.reqFunds();
    ib.reqPositionsOnce();

    // GUI init
    // Prefer X11 if available (helps when GLEW + GLX is needed under Wayland)
#ifdef GLFW_PLATFORM_X11
    glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
#endif
    if (!glfwInit()) { std::fprintf(stderr,"GLFW init failed\n"); return 1; }
    // Request a desktop OpenGL context (not GLES) so GLEW can initialize
    glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_API);
    glfwWindowHint(GLFW_CONTEXT_CREATION_API, GLFW_NATIVE_CONTEXT_API);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_ANY_PROFILE);
    GLFWwindow* win = glfwCreateWindow(720, 1060, "LaminarTradingFlow - Fast Order Entry", nullptr, nullptr);
    if (!win) { std::fprintf(stderr,"GLFW window failed\n"); return 1; }
    glfwMakeContextCurrent(win); glfwSwapInterval(1);

    #if defined(IMGUI_IMPL_OPENGL_LOADER_GLAD)
    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) {
        std::fprintf(stderr,"GLAD load failed\n"); return 1;
    }
    #elif defined(IMGUI_IMPL_OPENGL_LOADER_GLEW)
    glewExperimental = GL_TRUE; // required on core profiles
    GLenum glew_err = glewInit();
    (void)glGetError(); // swallow spurious GL error generated by glewInit
    if (glew_err != GLEW_OK) {
        std::fprintf(stderr,"GLEW init failed: %s\n",
                    reinterpret_cast<const char*>(glewGetErrorString(glew_err)));
        return 1;
    }
    #elif defined(IMGUI_IMPL_OPENGL_LOADER_GL3W)
    if (gl3wInit() != 0) {
        std::fprintf(stderr,"gl3w init failed\n"); return 1;
    }
    #endif

    IMGUI_CHECKVERSION(); ImGui::CreateContext(); ImGui::StyleColorsDark();
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    io.Fonts->AddFontFromFileTTF("external/imgui/misc/fonts/Roboto-Medium.ttf", 26.0f);
    ImGui_ImplGlfw_InitForOpenGL(win, true);
    ImGui_ImplOpenGL3_Init("#version 130");

    // Metrics & order manager
    Metrics metrics;
    OMType om(
        /*place*/ [&](const OrderRequest& rq, double lmt){
            return ib.placeLimit(rq.key.conId, /*localSymbol*/"", rq.action, rq.quantity, lmt, rq.ioc, rq.orderRef);
        },
        /*cancel*/ [&](int oid){ ib.cancelOrder(oid); },
        &metrics
    );
    Engine engine(ib, om, metrics);
    RecenterController recenter; recenter.init(&ib);

    // Persisted settings & warm-up status
    // Settings already loaded above as 'settings'

    // Apply persisted settings
    engine.state().riskPct          = settings.risk_pct;
    engine.state().maxSpread        = settings.max_spread;
    engine.state().staleMs          = settings.stale_ms;
    engine.state().maxQtyPerClick   = settings.max_qty_per_click;
    recenter.strikeStepPts          = settings.recenter_strike_step;
    recenter.driftThreshold         = settings.recenter_drift_pts;
    recenter.warmupTimeoutMs        = settings.recenter_warmup_timeout_ms;

    RiskGate riskGate;
    riskGate.set_window(settings.risk_max_orders, settings.risk_window_sec);

    // Start background refresher for funds/positions (configurable)
    std::unique_ptr<BackgroundRefresher> acct_refresher;
    if (settings.acct_refresh_enabled) {
        acct_refresher = std::make_unique<BackgroundRefresher>(ib, settings.acct_refresh_interval_ms);
    }

    struct WarmupState {
        bool done{false};
        std::chrono::system_clock::time_point when{};
    } warm;

    if (settings.auto_warmup) {
        run_hotpath_warmup_safe(metrics, engine);
        warm.done = true;
        warm.when = std::chrono::system_clock::now();
        settings.last_warmup_epoch =
            std::chrono::duration_cast<std::chrono::seconds>(warm.when.time_since_epoch()).count();
        ConfigStore::save(settings);
    } else {
        if (settings.last_warmup_epoch > 0) {
            warm.when = std::chrono::system_clock::time_point{ std::chrono::seconds(settings.last_warmup_epoch) };
        }
    }

    // Loop
    // auto lastFundsRefresh = std::chrono::steady_clock::now(); // moved to background
    std::string risk_msg; auto risk_msg_until = std::chrono::steady_clock::now();

    while (!glfwWindowShouldClose(win)) {
        // Data pumps
        engine.pollTicks();
        om.onTick();

        // Control bus (ACK latency, lifecycle)
        {
            ControlEvent ce;
            while (g_ctrl.pop(ce)) {
                switch (ce.kind) {
                    case ControlKind::OrderStatus: {
                        if (!std::strncmp(ce.status, "Submitted", 9) || !std::strncmp(ce.status, "PreSubmitted", 12) ||
                            !std::strncmp(ce.status, "PendingSubmit", 13) || !std::strncmp(ce.status, "Filled", 6)) {
                            OMType::Clock::time_point t_sub;
                            if (om.takeSubmitTime(ce.orderId, t_sub)) {
                                auto now  = OMType::Clock::now();
                                uint32_t us_ack = (uint32_t)std::chrono::duration_cast<std::chrono::microseconds>(now - t_sub).count();
                                metrics.ack_latency_us.add(us_ack);
                            }
                        }
                        if (!std::strncmp(ce.status, "Filled", 6) || !std::strncmp(ce.status, "Cancelled", 9) ||
                            !std::strncmp(ce.status, "ApiCancelled", 12) || !std::strncmp(ce.status, "Inactive", 8)) {
                            om.onOrderFilledOrCancelled(ce.orderId);
                            ib.reqFunds(); ib.reqPositionsOnce();
                        }
                    } break;
                    default: break;
                }
            }
        }

        // Dynamic ATM re‑centering (also handles 14:00 ET switch)
        recenter.tick(engine);

        // Periodic account refresh handled by BackgroundRefresher
        // if (std::chrono::steady_clock::now() - lastFundsRefresh > std::chrono::seconds(2)) {
        //     engine.refreshFunds();
        //     engine.refreshPositions();
        //     lastFundsRefresh = std::chrono::steady_clock::now();
        // }

        // Compute LEDs & guards
        bool twsConnected = ib.isConnected();
        std::string reasonC, reasonP;
        bool okC = engine.isHealthy('C', &reasonC);
        bool okP = engine.isHealthy('P', &reasonP);
        bool quotesFresh = engine.isUnderlyingFresh() && (engine.state().callStar.has_value() && engine.state().putStar.has_value());
        bool buttonsEnabled = twsConnected && (okC || okP);

        // GUI frame
        glfwPollEvents();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        // Auto-resize to fit content, constrained to viewport with small margins
        ImVec2 initial_size(640, 900);
        ImGui::SetNextWindowSize(initial_size, ImGuiCond_FirstUseEver);
        ImVec2 max_size(io.DisplaySize.x - 20.0f, io.DisplaySize.y - 40.0f);
        ImVec2 min_size(480.0f, 400.0f);
        if (max_size.x < min_size.x) max_size.x = min_size.x;
        if (max_size.y < min_size.y) max_size.y = min_size.y;
        ImGui::SetNextWindowSizeConstraints(min_size, max_size);
        ImGuiWindowFlags winFlags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize;
        ImGui::Begin("LaminarTradingFlow - Fast Order Entry", nullptr, winFlags);

        ImGui::TextUnformatted("LaminarTradingFlow - Fast Order Entry");
        ImGui::Separator();

        // Date & times (local shown; for NY clock, enable USE_DATE_TZ at build)
        auto now_t = std::time(nullptr); std::tm tm{}; LTF_LOCALTIME(&now_t, tm);
        char datebuf[32]; std::strftime(datebuf,sizeof(datebuf),"%Y-%m-%d",&tm);
        char localbuf[32]; std::strftime(localbuf,sizeof(localbuf),"%H:%M:%S %Z",&tm);
        ImGui::Text("Date: %s", datebuf);
#if USE_DATE_TZ
        {
            static std::chrono::system_clock::time_point last_ny_sec{};
            static std::string nystr_cached;
            auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
            if (now != last_ny_sec) {
                hh::zoned_time ny{ny_tz(), now};
                nystr_cached = hh::format("%H:%M:%S ET", ny);
                last_ny_sec = now;
            }
            ImGui::Text("New York Time: %s", nystr_cached.c_str());
        }
#else
        ImGui::Text("New York Time: (enable date/tz for ET)");
#endif
        ImGui::Text("Local Time: %s", localbuf);

        auto draw_led=[&](bool on){ auto* dl=ImGui::GetWindowDrawList(); ImVec2 p=ImGui::GetCursorScreenPos(); float r=6.0f; p.x+=r; p.y+=r; dl->AddCircleFilled(p,r, on?IM_COL32(75,200,75,255):IM_COL32(120,120,120,255)); ImGui::Dummy(ImVec2(r*2.2f,r*2.2f)); };
        draw_led(twsConnected); ImGui::SameLine(); ImGui::TextUnformatted("TWS Connection");
        draw_led(quotesFresh);  ImGui::SameLine(); ImGui::TextUnformatted("Quotes fresh");
        draw_led(buttonsEnabled); ImGui::SameLine(); ImGui::TextUnformatted("Buttons enabled");

        ImGui::Dummy(ImVec2(0,6));
        ImGui::Text("SPX Index: %.2f", engine.state().spxLast);
        recenter.ui_status_line();

        // Inputs: Risk %, Max Spread ($), Stale age (ms)
        ImGui::Dummy(ImVec2(0,6));
        ImGui::SetNextItemWidth(180);
        double rp = engine.state().riskPct;
        if (ImGui::InputDouble("Risk %% of Available Funds", &rp, 1.0, 5.0, "%.1f")) {
            rp = std::clamp(rp, 1.0, 100.0);
            engine.state().riskPct = rp;
            settings.risk_pct = rp;
            ConfigStore::save(settings);
        }

        ImGui::SetNextItemWidth(180);
        double ms = engine.state().maxSpread;
        if (ImGui::InputDouble("Max spread ($)", &ms, 0.05, 0.10, "%.2f")) {
            ms = std::max(0.05, ms);
            engine.state().maxSpread = ms;
            settings.max_spread = ms;
            ConfigStore::save(settings);
        }

        ImGui::SetNextItemWidth(180);
        int st = engine.state().staleMs;
        if (ImGui::InputInt("Stale age (ms)", &st, 100, 200)) {
            st = std::max(300, st);
            engine.state().staleMs = st;
            settings.stale_ms = st;
            ConfigStore::save(settings);
        }

        // Action buttons (per-button disable + risk gate)
        auto tooltip = [&](const std::string& why){
            if (!why.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", why.c_str());
        };
        ImGui::Dummy(ImVec2(0,4));
        float btnW = (ImGui::GetContentRegionAvail().x - 8.0f) * 0.5f;

        // Helper to set consistent button colors
        auto pushBtnColors = [](ImVec4 c){
            ImGui::PushStyleColor(ImGuiCol_Button, c);
            ImVec4 hov{std::min(c.x*1.10f,1.0f), std::min(c.y*1.10f,1.0f), std::min(c.z*1.10f,1.0f), c.w};
            ImVec4 act{c.x*0.90f, c.y*0.90f, c.z*0.90f, c.w};
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hov);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive,  act);
        };
        auto popBtnColors = [](){ ImGui::PopStyleColor(3); };

        ImGui::BeginDisabled(!okC);
        pushBtnColors(ImVec4(0.20f, 0.80f, 0.20f, 1.0f)); // brighter green
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f)); // bright white text
        if (ImGui::Button("Buy Call", ImVec2(btnW, 38))) {
            if (riskGate.try_admit()) engine.longSide('C');
            else { risk_msg = "Risk gate: rate-limited (orders/window)"; risk_msg_until = std::chrono::steady_clock::now() + std::chrono::seconds(2); }
        }
        ImGui::PopStyleColor(1); // text
        popBtnColors();
        ImGui::EndDisabled(); tooltip(okC ? "" : (reasonC.empty() ? "Unavailable" : reasonC));
        ImGui::SameLine();
        ImGui::BeginDisabled(!okP);
        pushBtnColors(ImVec4(0.90f, 0.20f, 0.20f, 1.0f)); // brighter red
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f)); // bright white text
        if (ImGui::Button("Buy Put",  ImVec2(btnW, 38))) {
            if (riskGate.try_admit()) engine.longSide('P');
            else { risk_msg = "Risk gate: rate-limited (orders/window)"; risk_msg_until = std::chrono::steady_clock::now() + std::chrono::seconds(2); }
        }
        ImGui::PopStyleColor(1); // text
        popBtnColors();
        ImGui::EndDisabled(); tooltip(okP ? "" : (reasonP.empty() ? "Unavailable" : reasonP));

        ImGui::Dummy(ImVec2(0,6));
        float centerX = (ImGui::GetContentRegionAvail().x - btnW) * 0.5f;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX()+centerX);
        if (ImGui::Button("Flatten", ImVec2(btnW, 36))) engine.flatten();
        ImGui::Dummy(ImVec2(0,4));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX()+centerX);
        if (ImGui::Button("Reverse", ImVec2(btnW, 36))) engine.reverse();

        if (std::chrono::steady_clock::now() < risk_msg_until && !risk_msg.empty())
            ImGui::TextUnformatted(risk_msg.c_str());

        ImGui::Dummy(ImVec2(0,6));
        ImGui::TextUnformatted("Open positions:");
        const auto& pos = engine.state().positions;
        if (pos.empty()) ImGui::TextUnformatted("— none —");
        for (auto& p : pos) {
            ImGui::BulletText("%0.0f %s %s x%d",
                p.strike, (p.right=='C')?"Call":"Put", p.expiry, p.qty);
        }

        // Risk controls (persisted)
        if (ImGui::CollapsingHeader("Risk controls", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::SetNextItemWidth(180);
            int mqc = engine.state().maxQtyPerClick;
            if (ImGui::InputInt("Max contracts / click", &mqc)) {
                mqc = std::max(1, mqc);
                engine.state().maxQtyPerClick = mqc;
                settings.max_qty_per_click = mqc;
                ConfigStore::save(settings);
            }

            ImGui::SetNextItemWidth(180);
            int mo = settings.risk_max_orders;
            if (ImGui::InputInt("Max orders / window", &mo)) {
                mo = std::max(1, mo);
                settings.risk_max_orders = mo;
                riskGate.set_window(settings.risk_max_orders, settings.risk_window_sec);
                ConfigStore::save(settings);
            }

            ImGui::SetNextItemWidth(180);
            int ws = settings.risk_window_sec;
            if (ImGui::InputInt("Window (s)", &ws)) {
                ws = std::max(1, ws);
                settings.risk_window_sec = ws;
                riskGate.set_window(settings.risk_max_orders, settings.risk_window_sec);
                ConfigStore::save(settings);
            }
        }

        // Advanced knobs for re‑centering (persisted)
        if (ImGui::CollapsingHeader("Advanced (re-centering)", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::SetNextItemWidth(180);
            double ss = recenter.strikeStepPts;
            if (ImGui::InputDouble("Strike step (pts)", &ss, 1.0, 1.0, "%.1f")) {
                ss = std::max(1.0, ss);
                recenter.strikeStepPts = ss;
                settings.recenter_strike_step = ss;
                ConfigStore::save(settings);
            }

            ImGui::SetNextItemWidth(180);
            double dt = recenter.driftThreshold;
            if (ImGui::InputDouble("Re-center drift (pts)", &dt, 0.5, 1.0, "%.1f")) {
                dt = std::max(0.5, dt);
                recenter.driftThreshold = dt;
                settings.recenter_drift_pts = dt;
                ConfigStore::save(settings);
            }

            ImGui::SetNextItemWidth(180);
            int wms = recenter.warmupTimeoutMs;
            if (ImGui::InputInt("Warm-up timeout (ms)", &wms, 100, 200)) {
                wms = std::max(300, wms);
                recenter.warmupTimeoutMs = wms;
                settings.recenter_warmup_timeout_ms = wms;
                ConfigStore::save(settings);
            }
        }

        // Warm-up panel (persisted)
        if (ImGui::CollapsingHeader("Warm-up", ImGuiTreeNodeFlags_DefaultOpen)) {
            auto draw_led_local = [&](bool on){
                auto* dl = ImGui::GetWindowDrawList();
                ImVec2 p = ImGui::GetCursorScreenPos();
                float r = 6.0f; p.x += r; p.y += r;
                dl->AddCircleFilled(p, r, on?IM_COL32(75,200,75,255):IM_COL32(120,120,120,255));
                ImGui::Dummy(ImVec2(r*2.2f, r*2.2f));
            };

            draw_led_local(warm.done); ImGui::SameLine();
            if (warm.when.time_since_epoch().count() > 0) {
                std::time_t tt = std::chrono::system_clock::to_time_t(warm.when);
                std::tm tm2{};
                LTF_LOCALTIME(&tt, tm2);
                char buf[32]; std::strftime(buf, sizeof(buf), "%H:%M:%S", &tm2);
                ImGui::Text("Warm-up completed at %s (this session)", buf);
            } else {
                ImGui::TextUnformatted("Warm-up not run (this session)");
            }

            ImGui::Text("Last warm-up (persisted): %s", format_epoch_local(settings.last_warmup_epoch).c_str());

            ImGui::Dummy(ImVec2(0,4));
            if (ImGui::Button("Re-run warm-up now")) {
                run_hotpath_warmup_safe(metrics, engine);
                warm.done = true;
                warm.when = std::chrono::system_clock::now();
                settings.last_warmup_epoch =
                    std::chrono::duration_cast<std::chrono::seconds>(warm.when.time_since_epoch()).count();
                ConfigStore::save(settings);
            }

            ImGui::SameLine();
            bool auto_on_start = settings.auto_warmup;
            if (ImGui::Checkbox("Auto at startup", &auto_on_start)) {
                settings.auto_warmup = auto_on_start;
                ConfigStore::save(settings);
            }
        }

        // System (background refresh & logging)
        if (ImGui::CollapsingHeader("System", ImGuiTreeNodeFlags_DefaultOpen)) {
            // Background account refresher controls
            bool bg_on = settings.acct_refresh_enabled;
            if (ImGui::Checkbox("Background account refresh", &bg_on)) {
                settings.acct_refresh_enabled = bg_on;
                if (bg_on) {
                    if (!acct_refresher) acct_refresher = std::make_unique<BackgroundRefresher>(ib, settings.acct_refresh_interval_ms);
                } else {
                    acct_refresher.reset();
                }
                ConfigStore::save(settings);
            }
            ImGui::SetNextItemWidth(180);
            int ari = settings.acct_refresh_interval_ms;
            if (ImGui::InputInt("Refresh interval (ms)", &ari, 100, 200)) {
                ari = std::max(200, ari);
                settings.acct_refresh_interval_ms = ari;
                if (acct_refresher) acct_refresher->setIntervalMs(ari);
                ConfigStore::save(settings);
            }

            ImGui::Dummy(ImVec2(0,4));
            ImGui::TextUnformatted("Logging (effective next launch)");
            std::filesystem::path effectiveLogDir = !settings.log_dir.empty() ? std::filesystem::path(settings.log_dir)
                                                                              : (ConfigStore::default_path().parent_path() / "logs");
            ImGui::Text("Log directory: %s", effectiveLogDir.string().c_str());
            bool rot = settings.log_rotate_daily;
            if (ImGui::Checkbox("Rotate daily", &rot)) { settings.log_rotate_daily = rot; ConfigStore::save(settings); }
            ImGui::SetNextItemWidth(180);
            int lmb = (int)std::min<uint64_t>(settings.log_max_bytes / (1024*1024), INT32_MAX);
            if (ImGui::InputInt("Max size (MB)", &lmb)) {
                lmb = std::max(1, lmb);
                settings.log_max_bytes = (uint64_t)lmb * 1024ull * 1024ull;
                ConfigStore::save(settings);
            }
            ImGui::SetNextItemWidth(180);
            int lmf = settings.log_max_files;
            if (ImGui::InputInt("Max files", &lmf)) { lmf = std::max(1, lmf); settings.log_max_files = lmf; ConfigStore::save(settings); }
        }

        // Performance panel (throttled)
        bool perf_open = ImGui::CollapsingHeader("Performance", ImGuiTreeNodeFlags_DefaultOpen);
        if (perf_open) {
            static std::chrono::steady_clock::time_point lastPerf{};
            static unsigned g50=0,g95=0,g99=0,g999=0;
            static unsigned p50=0,p95=0,p99=0,p999=0;
            static unsigned a50=0,a95=0,a99=0,a999=0;
            static unsigned b50=0,b95=0,b99=0,b999=0;
            static unsigned e50=0,e95=0,e99=0,e999=0;
            auto nowp = std::chrono::steady_clock::now();
            if (nowp - lastPerf > std::chrono::milliseconds(250)) {
                auto comp=[&](const MicroHist& h, unsigned& v50,unsigned& v95,unsigned& v99,unsigned& v999){ v50=h.pct(0.50); v95=h.pct(0.95); v99=h.pct(0.99); v999=h.pct(0.999); };
                comp(metrics.pretrade_guard_us, g50,g95,g99,g999);
                comp(metrics.place_call_us,     p50,p95,p99,p999);
                comp(metrics.ack_latency_us,    a50,a95,a99,a999);
                comp(metrics.button_to_place_us,b50,b95,b99,b999);
                comp(metrics.escalation_overshoot_us,e50,e95,e99,e999);
                lastPerf = nowp;
            }
            ImGui::Text("Pre-trade guard (us)  p50=%u  p95=%u  p99=%u  p99.9=%u", g50,g95,g99,g999);
            ImGui::Text("IB place() call (us)  p50=%u  p95=%u  p99=%u  p99.9=%u", p50,p95,p99,p999);
            ImGui::Text("Submit -> ACK (us)    p50=%u  p95=%u  p99=%u  p99.9=%u", a50,a95,a99,a999);
            ImGui::Text("Click -> place() (us) p50=%u  p95=%u  p99=%u  p99.9=%u", b50,b95,b99,b999);
            ImGui::Text("Escalation overshoot  p50=%u  p95=%u  p99=%u  p99.9=%u", e50,e95,e99,e999);
            ImGui::Text("SPMC queue size (approx): %zu", g_bq.size_approx());
        }

        ImGui::End();

        // Render
        ImGui::Render();
        int dw,dh; glfwGetFramebufferSize(win,&dw,&dh);
        glViewport(0,0,dw,dh);
        glClearColor(0.08f,0.08f,0.10f,1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(win);
    }

    ib.disconnect();
    ImGui_ImplOpenGL3_Shutdown(); ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext(); glfwDestroyWindow(win); glfwTerminate();
    return 0;
}
