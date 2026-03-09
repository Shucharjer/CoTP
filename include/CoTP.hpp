#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <coroutine>
#include <cstring>
#include <mutex>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>
#include "utility/arrcpy.hpp"
#include "utility/coro.hpp"
#include "utility/smvec.hpp"
#include "ctp/ThostFtdcTraderApi.h"
#include "ctp/ThostFtdcUserApiDataType.h"
#include "ctp/ThostFtdcUserApiStruct.h"

namespace CoTP {

namespace detail {

template <size_t Size>
void write_string(std::array<char, Size>& dst, std::string_view src) noexcept {
    if constexpr (Size == 0) {
        return;
    }
    dst.fill('\0');
    const auto max_len = Size - 1;
    const auto count   = std::min(src.size(), static_cast<size_t>(max_len));
    if (count > 0) {
        std::memcpy(dst.data(), src.data(), count);
    }
}

template <size_t Size>
void write_string(char (&dst)[Size], std::string_view src) noexcept {
    if constexpr (Size == 0) {
        return;
    }
    std::fill_n(dst, Size, '\0');
    const auto max_len = Size - 1;
    const auto count   = std::min(src.size(), static_cast<size_t>(max_len));
    if (count > 0) {
        std::memcpy(dst, src.data(), count);
    }
}

template <typename Response, size_t Inline>
void append_response(
    std::optional<smvec<Response, Inline>>& container,
    const Response& response) {
    if (!container) {
        container.emplace();
    }
    container->emplace_back(response);
}

inline void assign_rsp_info(
    std::optional<CThostFtdcRspInfoField>& target,
    const CThostFtdcRspInfoField* rsp_info) {
    if (rsp_info == nullptr || rsp_info->ErrorID == 0) {
        return;
    }
    target = *rsp_info;
}

} // namespace detail

namespace awaiters {

struct await_result {
    // NOLINTNEXTLINE
    [[nodiscard]] constexpr bool await_ready() const noexcept { return false; }

    void await_suspend(std::coroutine_handle<> handle) noexcept {
        handle_ = handle;
    }

    void finish() {
        if (!handle_) {
            return;
        }
        auto handle = std::exchange(handle_, std::coroutine_handle<>{});
        if (handle && !handle.done()) {
            handle.resume();
        }
    }

private:
    std::coroutine_handle<> handle_;
};

template <typename Result>
class typed_awaiter : public await_result {
public:
    using result_type = Result;

    result_type await_resume() { return std::move(result_); }

    [[nodiscard]] result_type& data() noexcept { return result_; }

private:
    result_type result_{};
};

template <typename Response, size_t Inline = 2>
struct response_result {
    std::optional<CThostFtdcRspInfoField> rspinfo;
    std::optional<smvec<Response, Inline>> responses;
};

using auth_awaiter =
    typed_awaiter<response_result<CThostFtdcRspAuthenticateField, 2>>;
using login_awaiter =
    typed_awaiter<response_result<CThostFtdcRspUserLoginField, 2>>;
using logout_awaiter =
    typed_awaiter<response_result<CThostFtdcUserLogoutField, 1>>;
using settlement_confirm_awaiter =
    typed_awaiter<response_result<CThostFtdcSettlementInfoConfirmField, 1>>;
using order_insert_awaiter =
    typed_awaiter<response_result<CThostFtdcInputOrderField, 1>>;
using order_action_awaiter =
    typed_awaiter<response_result<CThostFtdcInputOrderActionField, 1>>;
using qry_order_awaiter =
    typed_awaiter<response_result<CThostFtdcOrderField, 8>>;
using qry_trade_awaiter =
    typed_awaiter<response_result<CThostFtdcTradeField, 8>>;
using qry_investor_position_awaiter =
    typed_awaiter<response_result<CThostFtdcInvestorPositionField, 8>>;
using qry_trading_account_awaiter =
    typed_awaiter<response_result<CThostFtdcTradingAccountField, 4>>;
using qry_instrument_awaiter =
    typed_awaiter<response_result<CThostFtdcInstrumentField, 16>>;
using qry_depth_market_data_awaiter =
    typed_awaiter<response_result<CThostFtdcDepthMarketDataField, 4>>;

} // namespace awaiters

struct session_credentials {
    std::string_view broker_id;
    std::string_view user_id;
    std::string_view password;
    std::string_view investor_id;
    std::string_view app_id;
    std::string_view auth_code;
};

template <typename Derived>
class CoTPApi : public CThostFtdcTraderSpi {
public:
    explicit CoTPApi(const char* front_address)
        : api_(CThostFtdcTraderApi::CreateFtdcTraderApi()) {
        api_->RegisterSpi(this);
        api_->RegisterFront(const_cast<char*>(front_address));
        api_->SubscribePublicTopic(THOST_TERT_RESTART);
        api_->SubscribePrivateTopic(THOST_TERT_RESTART);
        api_->Init();
    }

    CoTPApi(const CoTPApi&)            = delete;
    CoTPApi& operator=(const CoTPApi&) = delete;
    CoTPApi(CoTPApi&&)                 = delete;
    CoTPApi& operator=(CoTPApi&&)      = delete;

    ~CoTPApi() noexcept {
        if (api_ != nullptr) {
            api_->Release();
            api_ = nullptr;
        }
    }

    void configure_session(const session_credentials& credentials) {
        if (!credentials.broker_id.empty()) {
            set_broker_id(credentials.broker_id);
        }
        if (!credentials.user_id.empty()) {
            set_user_id(credentials.user_id);
        }
        if (!credentials.password.empty()) {
            set_password(credentials.password);
        }
        if (!credentials.app_id.empty()) {
            set_app_id(credentials.app_id);
        }
        if (!credentials.auth_code.empty()) {
            set_auth_code(credentials.auth_code);
        }
        if (!credentials.investor_id.empty()) {
            set_investor_id(credentials.investor_id);
        }
    }

    void set_broker_id(std::string_view broker_id) {
        detail::write_string(broker_, broker_id);
    }

    void set_user_id(std::string_view user_id) {
        detail::write_string(user_, user_id);
        if (!investor_override_) {
            detail::write_string(investor_, user_id);
        }
    }

    void set_investor_id(std::string_view investor_id) {
        if (investor_id.empty()) {
            investor_override_ = false;
            investor_.fill('\0');
            if (!is_empty(user_)) {
                detail::write_string(
                    investor_, std::string_view{ user_.data() });
            }
        } else {
            investor_override_ = true;
            detail::write_string(investor_, investor_id);
        }
    }

    void set_password(std::string_view password) {
        detail::write_string(password_, password);
    }

    void set_app_id(std::string_view app_id) {
        detail::write_string(app_id_, app_id);
    }

    void set_auth_code(std::string_view auth_code) {
        detail::write_string(auth_, auth_code);
    }

    eager_coro<awaiters::auth_awaiter::result_type> req_auth() {
        if (!has_auth_prerequisites()) {
            co_return make_error_result<awaiters::auth_awaiter>(
                kInvalidConfiguration, "missing broker/user/app/auth code");
        }

        awaiters::auth_awaiter awaiter;
        const auto reqid = next_request_id();
        if (!register_request(reqid, awaiter)) {
            co_return make_error_result<awaiters::auth_awaiter>(
                kRequestRegistrationFailed, "unable to track auth request");
        }

        CThostFtdcReqAuthenticateField req{};
        arrcpy(req.BrokerID, broker_);
        arrcpy(req.UserID, user_);
        arrcpy(req.UserProductInfo, app_id_);
        arrcpy(req.AuthCode, auth_);

        const auto ret = api_->ReqAuthenticate(&req, reqid);
        if (ret != 0) {
            unregister_request(reqid);
            co_return make_error_result<awaiters::auth_awaiter>(
                ret, "ReqAuthenticate failed");
        }

        co_return co_await awaiter;
    }

    eager_coro<awaiters::login_awaiter::result_type> login() {
        if (!has_login_prerequisites()) {
            co_return make_error_result<awaiters::login_awaiter>(
                kInvalidConfiguration, "missing broker/user/password");
        }

        awaiters::login_awaiter awaiter;
        const auto reqid = next_request_id();
        if (!register_request(reqid, awaiter)) {
            co_return make_error_result<awaiters::login_awaiter>(
                kRequestRegistrationFailed, "unable to track login request");
        }

        CThostFtdcReqUserLoginField req{};
        arrcpy(req.BrokerID, broker_);
        arrcpy(req.UserID, user_);
        arrcpy(req.Password, password_);
        arrcpy(req.UserProductInfo, app_id_);

        const auto ret = api_->ReqUserLogin(&req, reqid);
        if (ret != 0) {
            unregister_request(reqid);
            co_return make_error_result<awaiters::login_awaiter>(
                ret, "ReqUserLogin failed");
        }

        co_return co_await awaiter;
    }

    eager_coro<awaiters::logout_awaiter::result_type> logout() {
        if (!has_login_prerequisites()) {
            co_return make_error_result<awaiters::logout_awaiter>(
                kInvalidConfiguration, "missing broker/user/password");
        }

        awaiters::logout_awaiter awaiter;
        const auto reqid = next_request_id();
        if (!register_request(reqid, awaiter)) {
            co_return make_error_result<awaiters::logout_awaiter>(
                kRequestRegistrationFailed, "unable to track logout request");
        }

        CThostFtdcUserLogoutField req{};
        arrcpy(req.BrokerID, broker_);
        arrcpy(req.UserID, user_);

        const auto ret = api_->ReqUserLogout(&req, reqid);
        if (ret != 0) {
            unregister_request(reqid);
            co_return make_error_result<awaiters::logout_awaiter>(
                ret, "ReqUserLogout failed");
        }

        co_return co_await awaiter;
    }

    eager_coro<awaiters::settlement_confirm_awaiter::result_type>
        confirm_settlement() {
        if (!has_trading_prerequisites()) {
            co_return make_error_result<awaiters::settlement_confirm_awaiter>(
                kInvalidConfiguration, "missing broker/investor context");
        }

        awaiters::settlement_confirm_awaiter awaiter;
        const auto reqid = next_request_id();
        if (!register_request(reqid, awaiter)) {
            co_return make_error_result<awaiters::settlement_confirm_awaiter>(
                kRequestRegistrationFailed, "unable to track confirm request");
        }

        CThostFtdcSettlementInfoConfirmField req{};
        arrcpy(req.BrokerID, broker_);
        arrcpy(req.InvestorID, investor_);

        const auto ret = api_->ReqSettlementInfoConfirm(&req, reqid);
        if (ret != 0) {
            unregister_request(reqid);
            co_return make_error_result<awaiters::settlement_confirm_awaiter>(
                ret, "ReqSettlementInfoConfirm failed");
        }

        co_return co_await awaiter;
    }

    eager_coro<awaiters::order_insert_awaiter::result_type>
        order_insert(CThostFtdcInputOrderField request) {
        if (!has_trading_prerequisites()) {
            co_return make_error_result<awaiters::order_insert_awaiter>(
                kInvalidConfiguration, "missing broker/investor context");
        }

        awaiters::order_insert_awaiter awaiter;
        const auto reqid = next_request_id();
        if (!register_request(reqid, awaiter)) {
            co_return make_error_result<awaiters::order_insert_awaiter>(
                kRequestRegistrationFailed, "unable to track order request");
        }

        arrcpy(request.BrokerID, broker_);
        arrcpy(request.InvestorID, investor_);
        arrcpy(request.UserID, user_);
        request.RequestID = reqid;

        const auto ret = api_->ReqOrderInsert(&request, reqid);
        if (ret != 0) {
            unregister_request(reqid);
            co_return make_error_result<awaiters::order_insert_awaiter>(
                ret, "ReqOrderInsert failed");
        }

        co_return co_await awaiter;
    }

    eager_coro<awaiters::order_action_awaiter::result_type>
        order_action(CThostFtdcInputOrderActionField request) {
        if (!has_trading_prerequisites()) {
            co_return make_error_result<awaiters::order_action_awaiter>(
                kInvalidConfiguration, "missing broker/investor context");
        }

        awaiters::order_action_awaiter awaiter;
        const auto reqid = next_request_id();
        if (!register_request(reqid, awaiter)) {
            co_return make_error_result<awaiters::order_action_awaiter>(
                kRequestRegistrationFailed, "unable to track action request");
        }

        arrcpy(request.BrokerID, broker_);
        arrcpy(request.InvestorID, investor_);
        arrcpy(request.UserID, user_);
        request.RequestID = reqid;

        const auto ret = api_->ReqOrderAction(&request, reqid);
        if (ret != 0) {
            unregister_request(reqid);
            co_return make_error_result<awaiters::order_action_awaiter>(
                ret, "ReqOrderAction failed");
        }

        co_return co_await awaiter;
    }

    eager_coro<awaiters::qry_order_awaiter::result_type>
        query_orders(CThostFtdcQryOrderField request = {}) {
        if (!has_trading_prerequisites()) {
            co_return make_error_result<awaiters::qry_order_awaiter>(
                kInvalidConfiguration, "missing broker/investor context");
        }

        awaiters::qry_order_awaiter awaiter;
        const auto reqid = next_request_id();
        if (!register_request(reqid, awaiter)) {
            co_return make_error_result<awaiters::qry_order_awaiter>(
                kRequestRegistrationFailed, "unable to track order query");
        }

        arrcpy(request.BrokerID, broker_);
        arrcpy(request.InvestorID, investor_);

        const auto ret = api_->ReqQryOrder(&request, reqid);
        if (ret != 0) {
            unregister_request(reqid);
            co_return make_error_result<awaiters::qry_order_awaiter>(
                ret, "ReqQryOrder failed");
        }

        co_return co_await awaiter;
    }

    eager_coro<awaiters::qry_trade_awaiter::result_type>
        query_trades(CThostFtdcQryTradeField request = {}) {
        if (!has_trading_prerequisites()) {
            co_return make_error_result<awaiters::qry_trade_awaiter>(
                kInvalidConfiguration, "missing broker/investor context");
        }

        awaiters::qry_trade_awaiter awaiter;
        const auto reqid = next_request_id();
        if (!register_request(reqid, awaiter)) {
            co_return make_error_result<awaiters::qry_trade_awaiter>(
                kRequestRegistrationFailed, "unable to track trade query");
        }

        arrcpy(request.BrokerID, broker_);
        arrcpy(request.InvestorID, investor_);

        const auto ret = api_->ReqQryTrade(&request, reqid);
        if (ret != 0) {
            unregister_request(reqid);
            co_return make_error_result<awaiters::qry_trade_awaiter>(
                ret, "ReqQryTrade failed");
        }

        co_return co_await awaiter;
    }

    eager_coro<awaiters::qry_investor_position_awaiter::result_type>
        query_positions(CThostFtdcQryInvestorPositionField request = {}) {
        if (!has_trading_prerequisites()) {
            co_return make_error_result<
                awaiters::qry_investor_position_awaiter>(
                kInvalidConfiguration, "missing broker/investor context");
        }

        awaiters::qry_investor_position_awaiter awaiter;
        const auto reqid = next_request_id();
        if (!register_request(reqid, awaiter)) {
            co_return make_error_result<
                awaiters::qry_investor_position_awaiter>(
                kRequestRegistrationFailed, "unable to track position query");
        }

        arrcpy(request.BrokerID, broker_);
        arrcpy(request.InvestorID, investor_);

        const auto ret = api_->ReqQryInvestorPosition(&request, reqid);
        if (ret != 0) {
            unregister_request(reqid);
            co_return make_error_result<
                awaiters::qry_investor_position_awaiter>(
                ret, "ReqQryInvestorPosition failed");
        }

        co_return co_await awaiter;
    }

    eager_coro<awaiters::qry_trading_account_awaiter::result_type>
        query_trading_account(CThostFtdcQryTradingAccountField request = {}) {
        if (!has_trading_prerequisites()) {
            co_return make_error_result<awaiters::qry_trading_account_awaiter>(
                kInvalidConfiguration, "missing broker/investor context");
        }

        awaiters::qry_trading_account_awaiter awaiter;
        const auto reqid = next_request_id();
        if (!register_request(reqid, awaiter)) {
            co_return make_error_result<awaiters::qry_trading_account_awaiter>(
                kRequestRegistrationFailed,
                "unable to track trading account query");
        }

        arrcpy(request.BrokerID, broker_);
        arrcpy(request.InvestorID, investor_);

        const auto ret = api_->ReqQryTradingAccount(&request, reqid);
        if (ret != 0) {
            unregister_request(reqid);
            co_return make_error_result<awaiters::qry_trading_account_awaiter>(
                ret, "ReqQryTradingAccount failed");
        }

        co_return co_await awaiter;
    }

    eager_coro<awaiters::qry_instrument_awaiter::result_type>
        query_instruments(CThostFtdcQryInstrumentField request = {}) {
        awaiters::qry_instrument_awaiter awaiter;
        const auto reqid = next_request_id();
        if (!register_request(reqid, awaiter)) {
            co_return make_error_result<awaiters::qry_instrument_awaiter>(
                kRequestRegistrationFailed, "unable to track instrument query");
        }

        const auto ret = api_->ReqQryInstrument(&request, reqid);
        if (ret != 0) {
            unregister_request(reqid);
            co_return make_error_result<awaiters::qry_instrument_awaiter>(
                ret, "ReqQryInstrument failed");
        }

        co_return co_await awaiter;
    }

    eager_coro<awaiters::qry_depth_market_data_awaiter::result_type>
        query_depth_market_data(
            CThostFtdcQryDepthMarketDataField request = {}) {
        awaiters::qry_depth_market_data_awaiter awaiter;
        const auto reqid = next_request_id();
        if (!register_request(reqid, awaiter)) {
            co_return make_error_result<
                awaiters::qry_depth_market_data_awaiter>(
                kRequestRegistrationFailed, "unable to track depth data query");
        }

        const auto ret = api_->ReqQryDepthMarketData(&request, reqid);
        if (ret != 0) {
            unregister_request(reqid);
            co_return make_error_result<
                awaiters::qry_depth_market_data_awaiter>(
                ret, "ReqQryDepthMarketData failed");
        }

        co_return co_await awaiter;
    }

protected:
    void OnRspAuthenticate(
        CThostFtdcRspAuthenticateField* pRspAuthenticateField,
        CThostFtdcRspInfoField* pRspInfo, int nRequestID,
        bool bIsLast) override {
        handle_response<awaiters::auth_awaiter>(
            nRequestID, pRspAuthenticateField, pRspInfo, bIsLast);
    }

    void OnRspUserLogin(
        CThostFtdcRspUserLoginField* pRspUserLogin,
        CThostFtdcRspInfoField* pRspInfo, int nRequestID,
        bool bIsLast) override {
        handle_response<awaiters::login_awaiter>(
            nRequestID, pRspUserLogin, pRspInfo, bIsLast);
    }

    void OnRspUserLogout(
        CThostFtdcUserLogoutField* pUserLogout,
        CThostFtdcRspInfoField* pRspInfo, int nRequestID,
        bool bIsLast) override {
        handle_response<awaiters::logout_awaiter>(
            nRequestID, pUserLogout, pRspInfo, bIsLast);
    }

    void OnRspSettlementInfoConfirm(
        CThostFtdcSettlementInfoConfirmField* pSettlementInfoConfirm,
        CThostFtdcRspInfoField* pRspInfo, int nRequestID,
        bool bIsLast) override {
        handle_response<awaiters::settlement_confirm_awaiter>(
            nRequestID, pSettlementInfoConfirm, pRspInfo, bIsLast);
    }

    void OnRspOrderInsert(
        CThostFtdcInputOrderField* pInputOrder,
        CThostFtdcRspInfoField* pRspInfo, int nRequestID,
        bool bIsLast) override {
        handle_response<awaiters::order_insert_awaiter>(
            nRequestID, pInputOrder, pRspInfo, bIsLast);
    }

    void OnRspOrderAction(
        CThostFtdcInputOrderActionField* pInputOrderAction,
        CThostFtdcRspInfoField* pRspInfo, int nRequestID,
        bool bIsLast) override {
        handle_response<awaiters::order_action_awaiter>(
            nRequestID, pInputOrderAction, pRspInfo, bIsLast);
    }

    void OnRspQryOrder(
        CThostFtdcOrderField* pOrder, CThostFtdcRspInfoField* pRspInfo,
        int nRequestID, bool bIsLast) override {
        handle_response<awaiters::qry_order_awaiter>(
            nRequestID, pOrder, pRspInfo, bIsLast);
    }

    void OnRspQryTrade(
        CThostFtdcTradeField* pTrade, CThostFtdcRspInfoField* pRspInfo,
        int nRequestID, bool bIsLast) override {
        handle_response<awaiters::qry_trade_awaiter>(
            nRequestID, pTrade, pRspInfo, bIsLast);
    }

    void OnRspQryInvestorPosition(
        CThostFtdcInvestorPositionField* pInvestorPosition,
        CThostFtdcRspInfoField* pRspInfo, int nRequestID,
        bool bIsLast) override {
        handle_response<awaiters::qry_investor_position_awaiter>(
            nRequestID, pInvestorPosition, pRspInfo, bIsLast);
    }

    void OnRspQryTradingAccount(
        CThostFtdcTradingAccountField* pTradingAccount,
        CThostFtdcRspInfoField* pRspInfo, int nRequestID,
        bool bIsLast) override {
        handle_response<awaiters::qry_trading_account_awaiter>(
            nRequestID, pTradingAccount, pRspInfo, bIsLast);
    }

    void OnRspQryInstrument(
        CThostFtdcInstrumentField* pInstrument,
        CThostFtdcRspInfoField* pRspInfo, int nRequestID,
        bool bIsLast) override {
        handle_response<awaiters::qry_instrument_awaiter>(
            nRequestID, pInstrument, pRspInfo, bIsLast);
    }

    void OnRspQryDepthMarketData(
        CThostFtdcDepthMarketDataField* pDepthMarketData,
        CThostFtdcRspInfoField* pRspInfo, int nRequestID,
        bool bIsLast) override {
        handle_response<awaiters::qry_depth_market_data_awaiter>(
            nRequestID, pDepthMarketData, pRspInfo, bIsLast);
    }

private:
    static constexpr int kInvalidConfiguration      = -1001;
    static constexpr int kRequestRegistrationFailed = -1002;

    template <typename AwaiterT>
    typename AwaiterT::result_type
        make_error_result(int error_id, std::string_view message) const {
        typename AwaiterT::result_type result{};
        result.rspinfo.emplace();
        result.rspinfo->ErrorID = error_id;
        if (!message.empty()) {
            detail::write_string(result.rspinfo->ErrorMsg, message);
        }
        return result;
    }

    template <typename AwaiterT>
    [[nodiscard]] bool register_request(int request_id, AwaiterT& awaiter) {
        std::scoped_lock lock(requests_mutex_);
        return requests_.emplace(request_id, &awaiter).second;
    }

    void unregister_request(int request_id) {
        std::scoped_lock lock(requests_mutex_);
        requests_.erase(request_id);
    }

    template <typename AwaiterT>
    AwaiterT* find_awaiter(int request_id) {
        std::scoped_lock lock(requests_mutex_);
        auto it = requests_.find(request_id);
        if (it == requests_.end()) {
            return nullptr;
        }
        return static_cast<AwaiterT*>(it->second);
    }

    template <typename AwaiterT>
    void finalize_request(AwaiterT& awaiter, int request_id, bool is_last) {
        if (!is_last) {
            return;
        }
        unregister_request(request_id);
        awaiter.finish();
    }

    template <typename AwaiterT, typename Response>
    void handle_response(
        int request_id, Response* response, CThostFtdcRspInfoField* rsp_info,
        bool is_last) {
        auto* awaiter = find_awaiter<AwaiterT>(request_id);
        if (awaiter == nullptr) {
            return;
        }

        auto& result = awaiter->data();
        if (response != nullptr) {
            detail::append_response(result.responses, *response);
        }
        detail::assign_rsp_info(result.rspinfo, rsp_info);
        finalize_request(*awaiter, request_id, is_last);
    }

    template <size_t Size>
    [[nodiscard]] static bool
        is_empty(const std::array<char, Size>& field) noexcept {
        return field[0] == '\0';
    }

    [[nodiscard]] bool has_auth_prerequisites() const noexcept {
        return !is_empty(broker_) && !is_empty(user_) && !is_empty(app_id_) &&
               !is_empty(auth_);
    }

    [[nodiscard]] bool has_login_prerequisites() const noexcept {
        return !is_empty(broker_) && !is_empty(user_) && !is_empty(password_);
    }

    [[nodiscard]] bool has_trading_prerequisites() const noexcept {
        return !is_empty(broker_) && !is_empty(investor_);
    }

    [[nodiscard]] int next_request_id() noexcept {
        return request_id_.fetch_add(1, std::memory_order_relaxed);
    }

    std::array<char, sizeof(TThostFtdcBrokerIDType)> broker_{};
    std::array<char, sizeof(TThostFtdcUserIDType)> user_{};
    std::array<char, sizeof(TThostFtdcInvestorIDType)> investor_{};
    std::array<char, sizeof(TThostFtdcProductInfoType)> app_id_{};
    std::array<char, sizeof(TThostFtdcAuthCodeType)> auth_{};
    std::array<char, sizeof(TThostFtdcPasswordType)> password_{};
    bool investor_override_ = false;

    CThostFtdcTraderApi* api_ = nullptr;
    std::atomic<int> request_id_{ 1 };
    std::unordered_map<int, awaiters::await_result*> requests_;
    std::mutex requests_mutex_;
};

} // namespace CoTP
