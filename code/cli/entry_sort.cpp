#include "entry_sort.hpp"

#include <mado/common/fuzzy_match.hpp>
#include <mado/common/text_utils.hpp>
#include <mado/common/thread_group.hpp>
#include <mado/repository/repository.hpp>

#include <algorithm>
#include <atomic>
#include <barrier>
#include <compare>
#include <exception>
#include <latch>
#include <mutex>
#include <sstream>

namespace cli {

namespace {

constexpr size_t MAX_SORT_WORKERS = static_cast<size_t>(std::barrier<>::max());

template <class Iterator, class Compare>
void parallel_stable_sort(Iterator first, Iterator last, size_t worker_count,
                          const Compare &compare) {
    if (worker_count == mado::repository::DEFAULT_WORKER_COUNT) {
        std::stable_sort(first, last, compare);
        return;
    }

    std::barrier phase(static_cast<std::ptrdiff_t>(worker_count));
    std::latch start(1);
    bool launch_failed = false;
    std::atomic<bool> stopped{false};
    const auto count = static_cast<size_t>(last - first);
    const auto boundary = [&](size_t worker) {
        return first + count / worker_count * worker + std::min(count % worker_count, worker);
    };
    const auto run_worker = [&](size_t worker) {
        try {
            if (!stopped.load(std::memory_order_relaxed))
                std::stable_sort(boundary(worker), boundary(worker + 1), compare);

            for (size_t width = 1; width < worker_count; width *= 2) {
                phase.arrive_and_wait();
                if (stopped.load(std::memory_order_relaxed) ||
                    worker % (width * 2) != 0 || width >= worker_count - worker)
                    continue;

                const auto range_first = boundary(worker);
                const auto middle = boundary(worker + width);
                const auto range_last = boundary(worker + std::min(width * 2, worker_count - worker));
                if (range_first != middle && middle != range_last &&
                    compare(*middle, *(middle - 1)))
                    std::inplace_merge(range_first, middle, range_last, compare);
            }
            phase.arrive_and_wait();
        } catch (...) {
            stopped.store(true, std::memory_order_relaxed);
            // Other workers can finish their synchronization rounds even if
            // this worker fails during comparison or allocation.
            phase.arrive_and_drop();
            throw;
        }
    };

    std::mutex error_mutex;
    std::exception_ptr worker_error;

    // Start only after all requested threads exist. The group joins them
    // before the synchronization state is destroyed, also on exceptional exits.
    mado::common::Thread_Group workers;
    try {
        for (size_t worker = 1; worker < worker_count; ++worker) {
            workers.start([&, worker] {
                start.wait();
                if (launch_failed)
                    return;

                try {
                    run_worker(worker);
                } catch (...) {
                    std::lock_guard lock(error_mutex);
                    if (!worker_error)
                        worker_error = std::current_exception();
                }
            });
        }
    } catch (const std::system_error &error) {
        launch_failed = true;
        start.count_down();
        throw std::system_error(error.code(), "Cannot start sorting worker");
    } catch (...) {
        launch_failed = true;
        start.count_down();
        throw;
    }

    start.count_down();
    run_worker(0);
    workers.join();

    if (worker_error)
        std::rethrow_exception(worker_error);
}

std::optional<Sort_Field> parse_sort_field(const std::string &name) {
    static const std::pair<std::string, Sort_Field> fields[] = {
        {"time", Sort_Field::Time},
        {"mtime", Sort_Field::Mtime},
        {"path", Sort_Field::Path},
        {"name", Sort_Field::Name},
        {"priority", Sort_Field::Priority},
        {"deadline", Sort_Field::Deadline},
        {"status", Sort_Field::Status},
        {"tags", Sort_Field::Tags},
        {"body", Sort_Field::Body},
    };

    const auto found = mado::common::find_fuzzy_match(
        name, fields, [](const auto &item) -> const std::string & { return item.first; });
    if (found == std::end(fields))
        return std::nullopt;
    return found->second;
}

std::string join_tags(const mado::entry::Entry &entry) {
    std::string result;
    for (const auto &tag : entry.tags())
        result += tag;
    return result;
}

std::strong_ordering compare_entries(const mado::entry::Entry &a,
                                     const mado::entry::Entry &b,
                                     Sort_Field field) {
    switch (field) {
    case Sort_Field::Time:
        return a.time() <=> b.time();
    case Sort_Field::Mtime:
        return a.mtime() <=> b.mtime();
    case Sort_Field::Path:
        return a.path() <=> b.path();
    case Sort_Field::Body:
        return a.body() <=> b.body();
    case Sort_Field::Name:
        return a.name() <=> b.name();
    case Sort_Field::Priority:
        return a.priority() <=> b.priority();
    case Sort_Field::Deadline:
        return a.deadline() <=> b.deadline();
    case Sort_Field::Status:
        return a.status() <=> b.status();
    case Sort_Field::Tags:
        return join_tags(a) <=> join_tags(b);
    }

    // Equal means the entries tie on this field, so sorting checks the next
    // criterion. If all criteria tie, stable_sort preserves their original order.
    return std::strong_ordering::equal;
}

} // namespace

std::optional<std::vector<Sort_Criterion>> parse_sort(const std::string &spec) {
    if (spec.empty())
        return std::nullopt;

    std::vector<Sort_Criterion> criteria;
    std::istringstream input(spec);
    std::string token;
    while (std::getline(input, token, ',')) {
        mado::common::trim_inplace(token);
        if (token.empty())
            continue;

        const bool descending = token.front() == '-';
        if (descending || token.front() == '+') {
            token.erase(0, 1);
            mado::common::trim_inplace(token);
        }
        if (token.empty())
            return std::nullopt;

        auto field = parse_sort_field(token);
        if (!field)
            return std::nullopt;
        criteria.push_back({*field, descending});
    }
    return criteria;
}

bool sort_uses_field(const std::vector<Sort_Criterion> &criteria, Sort_Field field) {
    return std::any_of(criteria.begin(), criteria.end(), [&](const auto &criterion) {
        return criterion.field == field;
    });
}

void sort_entries(std::vector<mado::entry::Entry> &entries,
                  const std::vector<Sort_Criterion> &criteria) {
    sort_entries(entries, criteria, mado::repository::DEFAULT_WORKER_COUNT);
}

void sort_entries(std::vector<mado::entry::Entry> &entries,
                  const std::vector<Sort_Criterion> &criteria, size_t worker_count) {
    if (worker_count == 0 || worker_count > MAX_SORT_WORKERS)
        throw Sort_Error("Worker count must be between " +
                         std::to_string(mado::repository::DEFAULT_WORKER_COUNT) + " and " +
                         std::to_string(MAX_SORT_WORKERS));

    if (!criteria.empty()) {
        const auto compare = [&](const auto &a, const auto &b) {
            for (const auto &criterion : criteria) {
                const auto order = compare_entries(a, b, criterion.field);
                if (order != 0)
                    return criterion.descending ? order > 0 : order < 0;
            }
            return false;
        };

        parallel_stable_sort(entries.begin(), entries.end(), worker_count, compare);
    }
}

} // namespace cli
