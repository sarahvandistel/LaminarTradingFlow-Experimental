#pragma once
#include "ib_client.h"
#include "order_manager.h"
#include "gamma.h"
#include <vector>
#include <string>
#include <optional>

struct TargetSelection {
    OptionKey callStar;
    OptionKey putStar;
    std::optional<OptionKey> atmCall, atmPut, upCall, upPut, dnCall, dnPut;
};

class Engine {
public:
    Engine(IbClient& ib, OrderManager& om) : ib_(ib), om_(om) {}

    void refreshActiveExpiry();        // choose 0-DTE or 1-DTE based on New York time
    void updateSubscriptions();        // ensure ATM±1 (6 contracts) are subscribed
    TargetSelection selectHighestGamma();
    int sizeContracts(double riskPct, const OptionKey& k, const OptionQuote& q, double availableFundsUSD);
    void onUiTick();

    // button handlers
    void longCall(double riskPct);
    void longPut(double riskPct);
    void closeAll();
    void reversePosition(double riskPct);

    // state the GUI needs
    void getVisiblePositions(std::vector<std::string>& rows);
    // chart data accessors omitted for brevity

private:
    IbClient& ib_;
    OrderManager& om_;
    // active expiry and strikes cache...
    // helper funcs: midPrice(), fundsUSD(), bestGamma()
};
