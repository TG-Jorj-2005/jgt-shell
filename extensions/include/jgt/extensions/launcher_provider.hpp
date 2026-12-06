#pragma once

#include <cstddef>
#include <cstdint>
#include <stop_token>
#include <string>
#include <vector>

#include <jgt/core/result.hpp>
#include <jgt/core/observable.hpp>
#include <jgt/core/subscription.hpp>
#include <jgt/core/time.hpp>

namespace jgt::extensions {

using QueryId = std::uint64_t;
using ProviderId = std::string_view;
using LauncherResultId = std::string;
using RequestHandle = core::Subscription;

template <class T>
using Completion = std::move_only_function<void(Result<T>)>;

struct LauncherQuery {
    QueryId id;
    std::string text;
    std::size_t maxResults;
    std::size_t maxResultBytes;
    core::MonoTime deadline;
};

struct LauncherResult {
    LauncherResultId id;
    std::string title;
    std::string subtitle;
    std::string icon;
};

struct LauncherResults {
    QueryId query;
    std::vector<LauncherResult> entries;
    core::Availability availability = core::Availability::Available;
};

struct ActionContext {
    core::MonoTime deadline;
    bool confirmed = false;
};

enum class ActionReceipt { Accepted, OutcomeUnknown };

class LauncherProvider {
public:
    virtual ~LauncherProvider() = default;
    virtual ProviderId id() const noexcept = 0;
    // The host supplies count, total result-byte and time bounds. Providers deliver
    // owned results on the main loop, keyed by query ID, and honor cancellation and deadlines.
    virtual Result<RequestHandle> query(LauncherQuery query, std::stop_token cancellation,
                                        Completion<LauncherResults> completion) = 0;
    // Revalidate the result at activation and require confirmation where applicable.
    virtual Result<RequestHandle> activate(LauncherResultId result, ActionContext context,
                                           Completion<ActionReceipt> completion) = 0;
};

} // namespace jgt::extensions
