#pragma once

#include <atomic>

namespace phide::app {

/**
 * @class WorkspaceTrustGuard
 * @brief Process-wide execution-service-level guard for Restricted Mode.
 *        Every execution service (ConPTY terminal, LiveServer, DAP debugger,
 *        LSP client, Notebook runner, and CLI linters) checks IsTrusted()
 *        before spawning any child process or executing untrusted workspace code.
 */
class WorkspaceTrustGuard {
public:
    /** @brief Updates the active workspace trust state for all execution services. */
    static void SetTrusted(bool trusted) noexcept {
        TrustedFlag().store(trusted, std::memory_order_release);
    }

    /** @brief Returns true when workspace code execution and child process spawning are permitted. */
    [[nodiscard]] static bool IsTrusted() noexcept {
        return TrustedFlag().load(std::memory_order_acquire);
    }

private:
    static std::atomic<bool>& TrustedFlag() noexcept {
        static std::atomic<bool> s_trusted{ true };
        return s_trusted;
    }
};

} // namespace phide::app
