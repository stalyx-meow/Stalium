#pragma once

namespace stalium::runtime {

struct ConcurrencyState;
struct Context;

ConcurrencyState *get_concurrency(const Context *context) noexcept;
void set_concurrency(Context *context, ConcurrencyState *state) noexcept;
void destroy_concurrency(ConcurrencyState *state) noexcept;
bool context_uses_moving_gc(const Context *context) noexcept;

bool has_concurrency_cancellation() noexcept;
bool current_concurrency_job_cancelled() noexcept;

} // namespace stalium::runtime
