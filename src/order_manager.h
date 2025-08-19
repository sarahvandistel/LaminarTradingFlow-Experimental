#pragma once
#include <chrono>
#include <queue>
#include <unordered_map>
#include <functional>
#include <cmath>
#include <string>
#include "metrics.h"

struct OrderKey { int conId{0}; char right{'C'}; double strike{0.0}; double minTick{0.05}; std::string expiry{"0-dte"}; };
struct OrderRequest { OrderKey key; std::string action; int quantity{0}; double lmtMid{0.0}; double lmtEdge{0.0}; bool ioc{true}; std::string orderRef; };

struct MidThenEdgeAfter3s {
    static constexpr std::chrono::seconds delay() { return std::chrono::seconds(3); }
    static inline double first_limit(const OrderRequest& rq) { return rq.lmtMid; }
    static inline double edge_limit(const OrderRequest& rq)  { return rq.lmtEdge; }
    static constexpr bool single_escalation() { return true; }
};

template <typename Policy = MidThenEdgeAfter3s>
class OrderManager {
public:
    using Clock = std::chrono::steady_clock;
    using PlaceOrderFn = std::function<int(const OrderRequest&, double)>;
    using CancelOrderFn = std::function<void(int)>;

    OrderManager(PlaceOrderFn place, CancelOrderFn cancel, Metrics* m = nullptr)
        : place_(std::move(place)), cancel_(std::move(cancel)), metrics_(m) {}

    int submitWithEscalation(const OrderRequest& rq, std::optional<Clock::time_point> t_click = std::nullopt) {
        const double p0 = roundToTick(Policy::first_limit(rq), rq.key.minTick);
        const auto t_before = Clock::now();
        const int oid = place_(rq, p0);
        const auto t_after  = Clock::now();

        if (metrics_) {
            uint32_t us_place = (uint32_t)std::chrono::duration_cast<std::chrono::microseconds>(t_after - t_before).count();
            metrics_->place_call_us.add(us_place);
            if (t_click.has_value()) {
                uint32_t us_full = (uint32_t)std::chrono::duration_cast<std::chrono::microseconds>(t_after - *t_click).count();
                metrics_->button_to_place_us.add(us_full);
            }
        }

        submit_times_[oid] = t_after;

        Ticket t; t.rq=rq; t.workingOrderId=oid; t.price=p0; t.escalated=false; t.deadline = t_after + Policy::delay();
        tickets_[oid] = std::move(t);
        heap_.push(HeapNode{tickets_[oid].deadline, oid});
        return oid;
    }

    void onOrderFilledOrCancelled(int orderId) { tickets_.erase(orderId); }

    bool takeSubmitTime(int orderId, Clock::time_point& out) {
        auto it = submit_times_.find(orderId);
        if (it == submit_times_.end()) return false;
        out = it->second; submit_times_.erase(it); return true;
    }

    void onTick() {
        const auto now = Clock::now();
        while (!heap_.empty() && heap_.top().when <= now) {
            auto e = heap_.top(); heap_.pop();
            auto it = tickets_.find(e.orderId);
            if (it == tickets_.end()) continue;
            auto& t = it->second;
            if (!t.escalated) {
                if (metrics_) {
                    auto overshoot = std::chrono::duration_cast<std::chrono::microseconds>(now - e.when).count();
                    if (overshoot > 0) metrics_->escalation_overshoot_us.add((uint32_t)overshoot);
                }
                cancel_(t.workingOrderId);
                const auto t_before = Clock::now();
                const double p1 = roundToTick(Policy::edge_limit(t.rq), t.rq.key.minTick);
                const int newId = place_(t.rq, p1);
                const auto t_after = Clock::now();
                if (metrics_) {
                    uint32_t us_place = (uint32_t)std::chrono::duration_cast<std::chrono::microseconds>(t_after - t_before).count();
                    metrics_->place_call_us.add(us_place);
                }
                submit_times_[newId] = t_after;
                t.escalated = true; t.workingOrderId = newId; t.price = p1;
            }
        }
    }

private:
    struct Ticket { OrderRequest rq; int workingOrderId{0}; double price{0.0}; bool escalated{false}; Clock::time_point deadline{}; };
    struct HeapNode { Clock::time_point when; int orderId; bool operator<(const HeapNode& o) const { return when > o.when; } };

    std::unordered_map<int, Ticket> tickets_;
    std::priority_queue<HeapNode> heap_;
    std::unordered_map<int, Clock::time_point> submit_times_;

    PlaceOrderFn place_; CancelOrderFn cancel_;
    Metrics* metrics_{nullptr};

    static double roundToTick(double px, double tick) {
        if (tick <= 0) return px;
        return std::round(px / tick) * tick;
    }
};
