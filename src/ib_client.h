#pragma once
#include <atomic>
#include <thread>
#include <mutex>
#include <unordered_map>
#include <vector>
#include <optional>
#include <string>
#include <chrono>
#include <functional>
#include <iostream>
#include <set>

#include "DefaultEWrapper.h"
#include "EReaderOSSignal.h"
#include "EReader.h"
#include "EClientSocket.h"
#include "Contract.h"
#include "Order.h"
#include "CommissionAndFeesReport.h"
#include "DepthMktDataDescription.h"
#include "Execution.h"
// Forward-declare to avoid hard include in header (we include in .cpp)
struct ContractDetails;

enum class EvKind : uint8_t { UnderlyingLast, OptQuote, OptGreek };

struct TickEvent {
    EvKind kind{};
    int    conId{0};
    char   right{'?'};
    double strike{0.0};
    double v1{0.0};
    double v2{0.0};
    uint64_t ts_ns{0};
};

struct OptionQuote { double bid=0, ask=0, last=0, iv=0, gamma=0; uint64_t ts_ns=0; };
struct PositionRec { int conId{0}; char right{'C'}; double strike{0.0}; char expiry[16]{}; int qty{0}; };

enum class ControlKind : uint8_t {
    OrderStatus,
    PositionSnapshotStart,
    PositionUpdate,
    PositionSnapshotEnd,
    AccountValue,
    Error
};

struct ControlEvent {
    ControlKind kind{};
    uint64_t    seq{0};
    int         orderId{0};
    PositionRec pos{};
    char accountKey[24]{};   // e.g., "AvailableFunds"
    char currency[8]{};      // e.g., "USD"
    double numericVal{0.0};
    char status[24]{};       // e.g., "Submitted","Filled","Cancelled"
    // Error payload (used when kind==Error)
    int  errId{0};
    int  errCode{0};
    char errMsg[128]{};
};

class IbClient : public DefaultEWrapper {
 public:
     IbClient();
     ~IbClient() override;

     bool connect(const char* host, int port, int clientId);
     void disconnect();
     bool isConnected() const { return connected_.load(); }

     // subscriptions
     void subSPX();
     int  subOption(int conId, const std::string& localSymbol, const std::string& exchange="SMART");
     void unsub(int tickerId);
     void unsubscribeOptionByConId(int conId);
     std::optional<int> tickerIdForConId(int conId) const;

     // contracts
     std::optional<ContractDetails> resolveOption(const std::string& expiry, double strike, const std::string& right);
     Contract buildSPXContract() const;

     // account & positions
     void reqFunds();
     void reqPositionsOnce();

     // orders
     int  placeLimit(int conId, const std::string& localSymbol, const std::string& action, int qty, double lmtPrice, bool ioc, const std::string& orderRef);
     void cancelOrder(int orderId);

     // state access
     double spxLast() const { return spxLast_; }
     double availableFunds() const { return availableFundsUSD_; }
     void clearPositions();
     std::vector<PositionRec> positions() const;

     // Data pumps
     std::function<void(const TickEvent&)> onEvent;
     std::function<void(const ControlEvent&)> onControl;

     // EWrapper overrides matching EWrapper_prototypes.h
     void nextValidId(OrderId orderId) override { std::lock_guard<std::mutex> lk(mu_); nextOrderId_ = orderId; }
     void currentTime(long) override {}
     void connectionClosed() override { connected_ = false; }
     void tickPrice(TickerId tickerId, TickType field, double price, const TickAttrib& attrib) override;
     void tickSize(TickerId tickerId, TickType field, Decimal size) override;
     void tickOptionComputation( TickerId tickerId, TickType tickType, int tickAttrib, double impliedVol, double delta,
                                 double optPrice, double pvDiv, double gamma, double vega, double theta, double undPrice) override;
     void contractDetails(int reqId, const ContractDetails& cd) override;
     void contractDetailsEnd(int reqId) override;
     void updateAccountValue(const std::string& key, const std::string& val, const std::string& currency, const std::string& accountName) override;
     void position( const std::string& account, const Contract& c, Decimal pos, double avgCost) override;
     void positionEnd() override;
     void orderStatus( OrderId orderId, const std::string& status, Decimal filled, Decimal remaining, double avgFillPrice,
                       long long permId, int parentId, double lastFillPrice, int clientId, const std::string& whyHeld, double mktCapPrice) override;
     void error(int id, time_t errorTime, int errorCode, const std::string& errorString, const std::string& advancedOrderRejectJson) override;

 private:
     void pump_();
     uint64_t now_ns_() const {
         return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
             std::chrono::steady_clock::now().time_since_epoch()).count();
     }

     EReaderOSSignal sig_{2000};
     EClientSocket client_{this, &sig_};
     std::thread reader_;
     std::atomic<bool> connected_{false};
     mutable std::mutex mu_;

     OrderId nextOrderId_{1};

     // tickerId bookkeeping
     std::atomic<int> nextTicker_{1000};
     std::unordered_map<int, int> tickerId_to_conId_;     // tickerId -> conId
     std::unordered_map<int, std::string> tickerId_to_localSymbol_;
     std::unordered_map<int, int> conId_to_tickerId_;     // conId -> tickerId

     // contract details responses
     std::unordered_map<int, ContractDetails> cd_results_;

     // underlying & quotes
     double spxLast_{0.0};
     double availableFundsUSD_{0.0};
     std::unordered_map<int, OptionQuote> optQuotes_; // conId -> quote

     // positions
     std::vector<PositionRec> positions_;

     // control sequence
     std::atomic<uint64_t> ctrl_seq_{0};
 };
