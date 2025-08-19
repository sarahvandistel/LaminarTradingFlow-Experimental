#include "ib_client.h"
#include "EReader.h"
#include "EReaderOSSignal.h"
#include "EClientSocket.h"
#include "Contract.h"
#include "Order.h"
#include "OrderCancel.h"
#include "ContractCondition.h"
#include "executioncondition.h"
#include "MarginCondition.h"
#include "OperatorCondition.h"
#include "PercentChangeCondition.h"
#include "PriceCondition.h"
#include "TimeCondition.h"
#include "rt_tuning.h"
#include <cstdio>
#include <cstring>

static inline void copy_cstr(char* dst, size_t dstN, const std::string& s) {
    std::snprintf(dst, dstN, "%s", s.c_str());
}

IbClient::IbClient() {}
IbClient::~IbClient() { disconnect(); }

bool IbClient::connect(const char* host, int port, int clientId) {
    if (connected_) return true;
    if (!client_.eConnect(host, port, clientId)) return false;
    connected_ = true;
    reader_ = std::thread([this]{ pump_(); });
    return true;
}

void IbClient::disconnect() {
    if (!connected_) return;
    connected_ = false;
    client_.eDisconnect();
    if (reader_.joinable()) reader_.join();
}

void IbClient::pump_() {
    // Optional tuning for the reader thread:
    ltf_set_current_thread_affinity_from_env("LTF_PIN_READER_CORE");
    ltf_set_current_thread_rt_from_env();

    EReader reader(&client_, &sig_);
    reader.start();
    while (connected_) {
        sig_.waitForSignal();
        reader.processMsgs();
    }
}

void IbClient::subSPX() {
    Contract c = buildSPXContract();
    int tid = nextTicker_.fetch_add(1);
    client_.reqMktData(tid, c, "233,236", false, false, TagValueListSPtr());
    tickerId_to_conId_[tid] = 0; // 0 denotes underlying
    tickerId_to_localSymbol_[tid] = "SPX";
}

int IbClient::subOption(int conId, const std::string& localSymbol, const std::string& exchange) {
    Contract c;
    c.conId = conId;
    c.symbol = "SPX";
    c.secType = "OPT";
    c.currency = "USD";
    c.exchange = exchange;
    c.localSymbol = localSymbol;
    int tid = nextTicker_.fetch_add(1);
    client_.reqMktData(tid, c, "236", false, false, TagValueListSPtr()); // Greeks
    tickerId_to_conId_[tid] = conId;
    tickerId_to_localSymbol_[tid] = localSymbol;
    conId_to_tickerId_[conId] = tid;
    return tid;
}

void IbClient::unsub(int tickerId) {
    client_.cancelMktData(tickerId);
    if (tickerId_to_conId_.count(tickerId)) {
        int conId = tickerId_to_conId_.at(tickerId);
        conId_to_tickerId_.erase(conId);
    }
    tickerId_to_conId_.erase(tickerId);
    tickerId_to_localSymbol_.erase(tickerId);
}

void IbClient::unsubscribeOptionByConId(int conId) {
    auto it = conId_to_tickerId_.find(conId);
    if (it != conId_to_tickerId_.end()) {
        int tid = it->second;
        unsub(tid);
    }
}

std::optional<int> IbClient::tickerIdForConId(int conId) const {
    auto it = conId_to_tickerId_.find(conId);
    if (it == conId_to_tickerId_.end()) return std::nullopt;
    return it->second;
}

std::optional<ContractDetails> IbClient::resolveOption(const std::string& expiry, double strike, const std::string& right) {
    Contract c;
    c.symbol = "SPX";
    c.secType = "OPT";
    c.exchange = "SMART";
    c.currency = "USD";
    c.tradingClass = "SPXW"; // weeklies for 0/1-dte
    c.lastTradeDateOrContractMonth = expiry; // yyyyMMdd
    c.right = right;
    c.strike = strike;

    int reqId = nextTicker_.fetch_add(1);
    cd_results_.erase(reqId);
    client_.reqContractDetails(reqId, c);

    for (int i=0;i<100;i++) { // up to ~2s
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        auto it = cd_results_.find(reqId);
        if (it != cd_results_.end()) return it->second;
    }
    return std::nullopt;
}

Contract IbClient::buildSPXContract() const {
    Contract c;
    c.symbol = "SPX";
    c.secType = "IND";
    c.currency = "USD";
    c.exchange = "CBOE";
    return c;
}

void IbClient::reqFunds() { client_.reqAccountSummary(9001, "All", "AvailableFunds"); }
void IbClient::reqPositionsOnce() { positions_.clear(); client_.reqPositions(); }

int IbClient::placeLimit(int conId, const std::string& localSymbol, const std::string& action, int qty, double lmtPrice, bool ioc, const std::string& orderRef) {
    Contract c;
    c.conId = conId; c.localSymbol = localSymbol;
    c.symbol="SPX"; c.secType="OPT"; c.currency="USD"; c.exchange="SMART";
    Order o; o.action=action; o.orderType="LMT"; o.lmtPrice=lmtPrice; 
    // IB's Order.totalQuantity is Decimal. Ensure we encode via DecimalFunctions so
    // shim/libbid produce a proper integer string, not denormal double bits.
    o.totalQuantity = DecimalFunctions::doubleToDecimal(static_cast<double>(qty));
    o.tif = ioc ? "IOC" : "DAY"; o.orderRef = orderRef;
    OrderId oid; { std::lock_guard<std::mutex> lk(mu_); oid = nextOrderId_++; }
    client_.placeOrder(oid, c, o);
    return (int)oid;
}

void IbClient::cancelOrder(int orderId) { client_.cancelOrder(orderId, OrderCancel()); }

void IbClient::clearPositions() { positions_.clear(); }
std::vector<PositionRec> IbClient::positions() const { return positions_; }

void IbClient::tickPrice(TickerId tickerId, TickType field, double price, const TickAttrib& attrib) {
    (void)attrib;
    if (field == LAST) {
        if (tickerId_to_conId_.count(tickerId) && tickerId_to_conId_.at(tickerId)==0) {
            spxLast_ = price;
            if (onEvent) onEvent(TickEvent{EvKind::UnderlyingLast, 0,'?',0.0, price,0.0, now_ns_()});
        }
    } else if (field==BID || field==ASK) {
        int conId = 0; if (tickerId_to_conId_.count(tickerId)) conId = tickerId_to_conId_.at(tickerId);
        if (conId>0) {
            auto& q = optQuotes_[conId];
            if (field==BID) q.bid = price; else q.ask = price;
            q.ts_ns = now_ns_();
            if (onEvent) onEvent(TickEvent{EvKind::OptQuote, conId,'?',0.0, q.bid,q.ask,q.ts_ns});
        }
    }
}

void IbClient::tickSize(TickerId, TickType, Decimal) {}

void IbClient::tickOptionComputation( TickerId tickerId, TickType tickType, int /*tickAttrib*/, double impliedVol, double /*delta*/,
                                      double /*optPrice*/, double /*pvDiv*/, double gamma, double /*vega*/, double /*theta*/, double /*undPrice*/) {
    if (tickType==MODEL_OPTION || tickType==OPTION_IMPLIED_VOL || tickType==OPTION_CALL_OPEN_INTEREST || tickType==OPTION_PUT_OPEN_INTEREST) {
        int conId = 0; if (tickerId_to_conId_.count(tickerId)) conId = tickerId_to_conId_.at(tickerId);
        if (conId>0) {
            auto& q = optQuotes_[conId];
            q.gamma = gamma; q.iv = impliedVol; q.ts_ns = now_ns_();
            if (onEvent) onEvent(TickEvent{EvKind::OptGreek, conId,'?',0.0, q.gamma,q.iv,q.ts_ns});
        }
    }
}

void IbClient::contractDetails(int reqId, const ContractDetails& cd) { cd_results_[reqId] = cd; }
void IbClient::contractDetailsEnd(int reqId) { (void)reqId; }

void IbClient::updateAccountValue(const std::string& key, const std::string& val, const std::string& currency, const std::string& accountName) {
    (void)accountName;
    if (key=="AvailableFunds" && currency=="USD") {
        try { availableFundsUSD_ = std::stod(val); } catch(...) {}
    }
    if (onControl) {
        ControlEvent ev; ev.kind = ControlKind::AccountValue;
        ev.seq = ctrl_seq_.fetch_add(1, std::memory_order_relaxed) + 1;
        copy_cstr(ev.accountKey, sizeof(ev.accountKey), key);
        copy_cstr(ev.currency, sizeof(ev.currency), currency);
        try { ev.numericVal = std::stod(val); } catch(...) { ev.numericVal = 0.0; }
        onControl(ev);
    }
}

void IbClient::position(const std::string& account, const Contract& c, Decimal pos, double avgCost) {
    (void)account; (void)avgCost;
    if (c.secType=="OPT" && pos>0) {
        PositionRec r; r.conId = c.conId; r.right = c.right.empty()?'C':c.right[0]; r.strike = c.strike;
        std::snprintf(r.expiry, sizeof(r.expiry), "%s", c.lastTradeDateOrContractMonth.c_str());
        // Positions callback passes Decimal for pos; convert via DecimalFunctions to int
        r.qty = (int)DecimalFunctions::decimalToDouble(pos);
        positions_.push_back(r);
        if (onControl) { ControlEvent ev; ev.kind=ControlKind::PositionUpdate; ev.seq=ctrl_seq_.fetch_add(1,std::memory_order_relaxed)+1; ev.pos=r; onControl(ev); }
    }
}
void IbClient::positionEnd() {
    if (onControl) { ControlEvent ev; ev.kind=ControlKind::PositionSnapshotEnd; ev.seq=ctrl_seq_.fetch_add(1,std::memory_order_relaxed)+1; onControl(ev); }
}

void IbClient::orderStatus( OrderId orderId, const std::string& status, Decimal, Decimal,
                           double, long long, int, double, int, const std::string&, double) {
    if (onControl) {
        ControlEvent ev; ev.kind=ControlKind::OrderStatus; ev.seq=ctrl_seq_.fetch_add(1,std::memory_order_relaxed)+1;
        ev.orderId=(int)orderId; copy_cstr(ev.status, sizeof(ev.status), status);
        onControl(ev);
    }
}

void IbClient::error(int id, time_t errorTime, int errorCode, const std::string& errorString, const std::string& advancedOrderRejectJson) {
    (void)errorTime; (void)advancedOrderRejectJson;
    std::cerr << "IB error id=" << id << " code=" << errorCode << " msg=" << errorString << std::endl;
    ControlEvent ev{}; ev.kind = ControlKind::Error;
    ev.seq = ctrl_seq_.fetch_add(1,std::memory_order_relaxed)+1;
    ev.errId = id;
    ev.errCode = errorCode;
    copy_cstr(ev.errMsg, sizeof(ev.errMsg), errorString);
    if (onControl) onControl(ev);
}
