#pragma once
#include <coroutine>
#include <cstdint>
#include <exception>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace CoTP {

namespace _coro { // NOLINT, internal

inline namespace _concepts {

template <typename T, typename... Args>
concept one_of = (std::same_as<T, Args> || ...);

template <typename T, template <typename...> typename>
constexpr bool _is_instance_of = false;
template <template <typename...> typename Template, typename... TArgs>
constexpr bool _is_instance_of<Template<TArgs...>, Template> = true;

template <typename T, template <typename...> typename Template>
concept instance_of = _is_instance_of<T, Template>;

template <typename T>
concept await_suspend_result =
    one_of<T, void, bool> || instance_of<T, std::coroutine_handle>;

template <typename Awaiter, typename Promise>
concept awaiter =
    requires(Awaiter& awaiter, std::coroutine_handle<Promise> handle) {
        { awaiter.await_ready() } -> std::convertible_to<bool>;
        { awaiter.await_suspend(handle) } -> await_suspend_result;
        awaiter.await_resume();
    };

template <typename Awaitable, typename Promise>
constexpr decltype(auto)
    get_awaiter(Awaitable&& awaitable, [[maybe_unused]] Promise&) noexcept {
    if constexpr (requires {
                      std::forward<Awaitable>(awaitable).operator co_await();
                  }) {
        return std::forward<Awaitable>(awaitable).operator co_await();
    } else if constexpr (requires {
                             operator co_await(
                                 std::forward<Awaitable>(awaitable));
                         }) {
        return operator co_await(std::forward<Awaitable>(awaitable));
    } else {
        return std::forward<Awaitable>(awaitable);
    }
}

template <typename Awaitable, typename Promise>
concept awaitable = requires(Awaitable&& awaitable, const Promise& promise) {
    {
        get_awaiter(std::forward<Awaitable>(awaitable), promise)
    } -> awaiter<Promise>;
};

} // namespace _concepts

enum class start_policy : uint8_t {
    lazy,
    eager
};

template <typename T, start_policy Launch = start_policy::lazy>
class _coro_promise;

template <typename T, start_policy Launch = start_policy::lazy>
class [[nodiscard]] coro {
public:
    using promise_type = _coro_promise<T, Launch>;
    using handle_type  = std::coroutine_handle<_coro_promise<T, Launch>>;

    explicit constexpr coro(handle_type handle) noexcept : handle_(handle) {}

    coro(const coro&)            = delete;
    coro& operator=(const coro&) = delete;

    constexpr coro(coro&& that) noexcept
        : handle_(std::exchange(that.handle_, {})) {}

    constexpr coro& operator=(coro&& that) noexcept {
        if (this != &that) [[likely]] {
            handle_ = std::exchange(that.handle_, {});
        }
        return *this;
    }

    constexpr ~coro() {
        if (handle_) {
            handle_.destroy();
        }
    }

    constexpr void detach() && noexcept {
        if (!handle_) {
            return;
        }

        if (handle_.done()) {
            handle_.destroy();
        } else {
            handle_.promise().mark_detached();
        }

        handle_ = {};
    }

    constexpr operator bool() const noexcept {
        return handle_ && !handle_.done();
    }

    constexpr T get() {
        if (!handle_) [[unlikely]] {
            throw std::runtime_error("invalid coroutine state");
        }

        if (!handle_.done()) {
            handle_.resume();
        }
        return handle_.promise().get();
    }

    class _awaitable {
    public:
        explicit constexpr _awaitable(handle_type handle) noexcept
            : handle_(handle) {}

        _awaitable(const _awaitable&)            = delete;
        _awaitable& operator=(const _awaitable&) = delete;
        _awaitable(_awaitable&&)                 = delete;
        _awaitable& operator=(_awaitable&&)      = delete;

        constexpr ~_awaitable() noexcept {
            if (handle_) {
                handle_.destroy();
            }
        }

        [[nodiscard]] constexpr bool await_ready() const noexcept {
            if constexpr (Launch == start_policy::eager) {
                return handle_.done();
            }
            return false;
        }

        template <typename Promise>
        constexpr auto
            await_suspend(std::coroutine_handle<Promise> handle) noexcept
            -> std::coroutine_handle<> {
            handle_.promise().set_continuation(handle);
            return handle_;
        }

        constexpr T await_resume() { return handle_.promise().get(); }

    private:
        handle_type handle_;
    };

    constexpr awaiter<promise_type> auto operator co_await() && noexcept {
        return _awaitable{ std::exchange(handle_, {}) };
    }

private:
    handle_type handle_;
};

template <typename T, start_policy Launch>
coro(std::coroutine_handle<_coro_promise<T, Launch>>) -> coro<T, Launch>;

struct _final_awaitable {
    // NOLINTNEXTLINE
    [[nodiscard]] constexpr bool await_ready() const noexcept { return false; }

    template <typename Promise>
    constexpr std::coroutine_handle<>
        await_suspend(std::coroutine_handle<Promise> handle) noexcept {
        Promise& promise = handle.promise();
        if (promise.continuation()) {
            return promise.continuation();
        }
        if (promise.detached()) {
            handle.destroy();
        }
        return std::noop_coroutine();
    }

    constexpr void await_resume() const noexcept {}
};

class _coro_promise_base {
public:
    void set_continuation(std::coroutine_handle<> continuation) noexcept {
        continuation_ = continuation;
    }

    [[nodiscard]] constexpr std::coroutine_handle<>
        continuation() const noexcept {
        return continuation_;
    }

    constexpr void mark_detached() noexcept { detached_ = true; }

    [[nodiscard]] constexpr bool detached() const noexcept { return detached_; }

    void unhandled_exception() noexcept { eptr_ = std::current_exception(); }

    [[nodiscard]] std::exception_ptr exception() const noexcept {
        return eptr_;
    }

    // NOLINTNEXTLINE
    [[nodiscard]] constexpr _final_awaitable final_suspend() const noexcept {
        return {};
    }

private:
    bool detached_ = false;
    std::exception_ptr eptr_;
    std::coroutine_handle<> continuation_;
};

template <typename T, start_policy Launch>
class _coro_promise : public _coro_promise_base {
    using _handle_type = std::coroutine_handle<_coro_promise>;

public:
    constexpr coro<T, Launch> get_return_object() noexcept {
        return coro{ _handle_type::from_promise(*this) };
    }

    using _initial_suspend_result = std::conditional_t<
        Launch == start_policy::lazy, std::suspend_always, std::suspend_never>;
    [[nodiscard]] constexpr auto initial_suspend() const noexcept
        -> _initial_suspend_result {
        return {};
    }

    template <typename Val>
    constexpr std::suspend_always
        yield_value(Val&& val) noexcept(std::is_nothrow_assignable_v<T, Val>) {
        value_ = std::forward<Val>(val);
        return {};
    }

    template <typename Val>
    constexpr void
        return_value(Val&& val) noexcept(std::is_nothrow_assignable_v<T, Val>) {
        value_ = std::forward<Val>(val);
    }

    T get() const {
        const auto eptr = exception();
        if (eptr) [[unlikely]] {
            std::rethrow_exception(eptr);
        }

        return value_;
    }

private:
    T value_;
};

template <start_policy Launch>
class _coro_promise<void, Launch> : public _coro_promise_base {
    using _handle_type = std::coroutine_handle<_coro_promise>;

public:
    constexpr coro<void, Launch> get_return_object() {
        return coro{ _handle_type::from_promise(*this) };
    }

    using _initial_suspend_result = std::conditional_t<
        Launch == start_policy::lazy, std::suspend_always, std::suspend_never>;
    [[nodiscard]] constexpr auto initial_suspend() const noexcept
        -> _initial_suspend_result {
        return {};
    }

    constexpr void return_void() noexcept {}

    void get() const {
        const auto eptr = exception();
        if (eptr) [[unlikely]] {
            std::rethrow_exception(eptr);
        }
    }
};

static_assert(awaitable<coro<void>, _coro_promise<void>>);
static_assert(awaitable<coro<void>&&, _coro_promise<void>>);

} // namespace _coro

using _coro::start_policy;

using _coro::coro;

template <typename T>
using lazy_coro = coro<T, _coro::start_policy::lazy>;

template <typename T>
using eager_coro = coro<T, start_policy::eager>;

} // namespace CoTP

using CoTP::coro;
using CoTP::eager_coro;
using CoTP::lazy_coro;
using CoTP::start_policy;
